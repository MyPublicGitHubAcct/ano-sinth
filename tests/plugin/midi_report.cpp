// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI control's measurements (M1.9 task 5, stage 1; docs/interop/midi-control.md):
// the tables in the write-up. Hidden: run with
//   brutalis_plugin_tests "[midi-report]"
// (timings in relwithdebinfo).

#include "midi_candidates.hpp"

#include "parameter_table.hpp"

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
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace mc = anoesis::test::midi;

namespace
{

constexpr int block = 512;

std::string fixed(double x, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

const std::vector<brutalis::Row>& rows()
{
    return brutalis::parameterTable().rows;
}

std::string_view lawName(mc::Law l)
{
    switch (l)
    {
    case mc::Law::linear:
        return "linear";
    case mc::Law::centredBipolar:
        return "centred (bipolar rows)";
    case mc::Law::centredAll:
        return "centred (every row)";
    }
    return {};
}

std::string_view takeoverName(mc::Takeover t)
{
    switch (t)
    {
    case mc::Takeover::jump:
        return "jump";
    case mc::Takeover::pickup:
        return "pickup (crossing)";
    case mc::Takeover::pickupEquals:
        return "pickup (equal)";
    }
    return {};
}

std::string_view ccRow(int number)
{
    switch (number)
    {
    case 72:
        return "filter.a.cutoff";
    case 73:
        return "filter.b.cutoff";
    default:
        return "filter_control.cutoff";
    }
}

std::string_view viewName(mc::HostView v)
{
    switch (v)
    {
    case mc::HostView::engineOnly:
        return "engine only";
    case mc::HostView::row:
        return "row set, host not told";
    case mc::HostView::audioThread:
        return "host told, audio thread";
    case mc::HostView::messageSet:
        return "host told, timer sets the value again";
    case mc::HostView::messageNotify:
        return "host told, timer notifies only";
    }
    return {};
}

double rms(const std::vector<float>& x)
{
    double sum = 0.0;
    for (const float v : x)
    {
        sum += static_cast<double>(v) * static_cast<double>(v);
    }
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(x.size(), 1)));
}

/// The difference of `b` from `a`, in dB re `a`'s RMS (-inf: the same bits).
std::string differenceDb(const std::vector<float>& a, const std::vector<float>& b)
{
    std::vector<float> d(a.size());
    bool same = true;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        d[i] = b[i] - a[i];
        same = same && sameBits(a[i], b[i]);
    }
    if (same)
    {
        return "identical";
    }
    return fixed(20.0 * std::log10(rms(d) / rms(a)), 1) + " dB";
}

std::shared_ptr<mc::CcMap> manualMap()
{
    auto map = std::make_shared<mc::CcMap>();
    map->reset(mc::Defaults::manual);
    return map;
}

juce::MidiBuffer note()
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::noteOn(1, 48, std::uint8_t{100}), 0);
    return m;
}

std::vector<float> renderWith(const mc::Settings& s, const juce::MidiBuffer& script, std::shared_ptr<mc::CcMap> map,
                              int length)
{
    auto p = mc::makeProcessor(1, block);
    mc::MidiFront front{*p, std::move(map), s};
    return mc::render(front, *p, script, mc::Render{.length = length, .block = block});
}

void lawsTable()
{
    std::cout << "\n### The laws over the table\n\n";
    std::size_t bipolar = 0;
    for (const auto& row : rows())
    {
        bipolar += mc::isBipolar(row) ? 1U : 0U;
    }
    std::cout << rows().size() << " rows, " << bipolar << " bipolar.\n\n";
    std::cout << "| Law | Step law | Bipolar rows whose 0 a CC reaches | Rows whose default a CC reaches | "
                 "Stepped rows: CCs per step (min-max) | Steps no CC reaches |\n|---|---|---|---|---|---|\n";
    for (const auto law : {mc::Law::linear, mc::Law::centredBipolar, mc::Law::centredAll})
    {
        for (const auto steps : {mc::StepLaw::nearest, mc::StepLaw::bins})
        {
            const mc::Settings s{.law = law, .steps = steps};
            std::size_t zeros = 0;
            std::size_t defaults = 0;
            int least = 128;
            int most = 0;
            int unreached = 0;
            for (const auto& row : rows())
            {
                bool zero = false;
                bool def = false;
                std::vector<int> perStep(static_cast<std::size_t>(std::max(row.steps, 1)), 0);
                for (int v = 0; v < 128; ++v)
                {
                    const float h = mc::hostValueOf(row, v, s);
                    const float value = brutalis::rowValueOf(row, h);
                    zero = zero || sameBits(std::abs(value), 0.0f);
                    def = def || sameBits(value, row.defaultValue);
                    if (row.kind == brutalis::Kind::stepped && row.steps > 1)
                    {
                        const auto k = static_cast<std::size_t>(std::lround(h * static_cast<float>(row.steps - 1)));
                        ++perStep[k];
                    }
                }
                zeros += mc::isBipolar(row) && zero ? 1U : 0U;
                defaults += def ? 1 : 0;
                if (row.kind == brutalis::Kind::stepped && row.steps > 1)
                {
                    least = std::min(least, *std::ranges::min_element(perStep));
                    most = std::max(most, *std::ranges::max_element(perStep));
                    unreached += static_cast<int>(std::ranges::count(perStep, 0));
                }
            }
            std::cout << "| " << lawName(law) << " | " << (steps == mc::StepLaw::bins ? "equal bins" : "nearest")
                      << " | " << zeros << " of " << bipolar << " | " << defaults << " of " << rows().size() << " | "
                      << least << "-" << most << " | " << unreached << " |\n";
        }
    }

    std::cout << "\n| Menu | Entries | Host steps | CCs past the entries, over host steps |\n|---|---|---|---|\n";
    for (const auto& row : rows())
    {
        if (row.kind != brutalis::Kind::choice || row.labels.empty() || std::cmp_equal(row.labels.size(), row.steps))
        {
            continue;
        }
        const auto last = static_cast<float>(row.labels.size() - 1) / static_cast<float>(row.steps - 1);
        int past = 0;
        for (int v = 0; v < 128; ++v)
        {
            past += mc::hostValueOf(row, v, mc::Settings{.menus = mc::MenuLaw::hostSteps}) > last ? 1 : 0;
        }
        std::cout << "| " << row.id << " | " << row.labels.size() << " | " << row.steps << " | " << past
                  << " of 128 |\n";
    }

    std::cout << "\n### A CC learned to the bend, at rest (64)\n\n| Bend range | Linear | Centred |\n|---|---|---|\n";
    for (const float range : {2.0f, 12.0f, 24.0f})
    {
        const auto cents = [&](mc::Law l)
        {
            return (static_cast<double>(mc::bendOf(64, l)) - 8192.0) / 8192.0 * static_cast<double>(range) * 100.0;
        };
        std::cout << "| " << range << " | " << fixed(cents(mc::Law::linear), 2) << " cents | "
                  << fixed(cents(mc::Law::centredBipolar), 2) << " cents |\n";
    }
}

void gmTable()
{
    std::cout << "\n### A General MIDI track's opening CCs (7 = 100, 10 = 64, 11 = 127, 91 = 40, 93 = 0) on the init "
                 "patch, one note\n\n";
    auto gm = note();
    const std::array<std::pair<int, int>, 5> opening{
        std::pair{7, 100}, std::pair{10, 64}, std::pair{11, 127}, std::pair{91, 40}, std::pair{93, 0},
    };
    for (const auto& [number, v] : opening)
    {
        gm.addEvent(juce::MidiMessage::controllerEvent(1, number, v), 0);
    }
    std::cout << "| CC | Knob (manual map) | Default | After the CC |\n|---|---|---|---|\n";
    const mc::Settings s{};
    for (const auto& [number, v] : opening)
    {
        const auto& e = *std::ranges::find_if(mc::manualMap(), [&](const mc::DefaultCc& d) { return d.cc == number; });
        const auto& row = rows()[mc::rowIndex(e.id)];
        std::cout << "| " << number << " = " << v << " | " << e.manual << " | " << fixed(row.defaultValue, 2) << " | "
                  << fixed(brutalis::rowValueOf(row, mc::hostValueOf(row, v, s)), 2) << " |\n";
    }
    const int length = 24000;
    const auto plain = renderWith(s, note(), manualMap(), length);
    const auto safe = std::make_shared<mc::CcMap>();
    safe->reset(mc::Defaults::gmSafe);
    std::cout << "\nThe output against the note alone: manual map "
              << differenceDb(plain, renderWith(s, gm, manualMap(), length)) << "; GM-safe map "
              << differenceDb(plain, renderWith(s, gm, safe, length)) << "; CCs off "
              << differenceDb(plain, renderWith(mc::Settings{.respondToCcs = false}, gm, manualMap(), length))
              << ". Level: note alone " << fixed(20.0 * std::log10(rms(plain)), 1) << " dBFS, with the manual map "
              << fixed(20.0 * std::log10(rms(renderWith(s, gm, manualMap(), length))), 1) << " dBFS.\n";
}

void takeoverTable()
{
    std::cout << "\n### Takeover: the 77 default-CC knobs at their defaults, a controller swept up from 0\n\n";
    std::cout
        << "| Takeover | Law | Knobs never picked up | First move, host value: mean | max |\n|---|---|---|---|---|\n";
    for (const auto takeover : {mc::Takeover::jump, mc::Takeover::pickup, mc::Takeover::pickupEquals})
    {
        for (const auto law : {mc::Law::linear, mc::Law::centredBipolar})
        {
            const mc::Settings s{.law = law, .takeover = takeover};
            std::size_t never = 0;
            double sum = 0.0;
            double most = 0.0;
            std::size_t count = 0;
            for (const auto& e : mc::manualMap())
            {
                if (e.id.empty())
                {
                    continue;
                }
                const auto& row = rows()[mc::rowIndex(e.id)];
                const float knob = brutalis::normalisedOf(row, row.defaultValue);
                std::optional<float> first;
                float before = std::nanf("");
                for (int v = 0; v < 128 && !first; ++v)
                {
                    const float h = mc::hostValueOf(row, v, s);
                    bool take = takeover == mc::Takeover::jump;
                    if (takeover == mc::Takeover::pickupEquals)
                    {
                        take = sameBits(h, knob);
                    }
                    if (takeover == mc::Takeover::pickup)
                    {
                        take = std::abs(h - knob) <= 0.5f / 127.0f ||
                               (!std::isnan(before) && (before - knob) * (h - knob) <= 0.0f);
                    }
                    before = h;
                    if (take)
                    {
                        first = std::abs(h - knob);
                    }
                }
                if (!first)
                {
                    ++never;
                    continue;
                }
                sum += *first;
                most = std::max(most, static_cast<double>(*first));
                ++count;
            }
            std::cout << "| " << takeoverName(takeover) << " | " << lawName(law) << " | " << never << " | "
                      << fixed(count > 0 ? sum / static_cast<double>(count) : 0.0, 3) << " | " << fixed(most, 3)
                      << " |\n";
        }
    }
}

void viewTable()
{
    std::cout << "\n### The host's view: recorded, then played back with the host's lane\n\n";
    std::cout << "Main Volume (CC 7) swept 0-127-0 over 1 s, a CC every 5 ms, one note; the host records each "
                 "notification at its play position and plays the lane back with the same MIDI. Timer: 30 ms.\n\n";
    std::cout << "| View | Notifications | On the audio thread | Playback against the recording |\n|---|---|---|---|\n";
    auto script = note();
    for (int i = 0; i <= 200; ++i)
    {
        const int v = i <= 100 ? (i * 127) / 100 : ((200 - i) * 127) / 100;
        script.addEvent(juce::MidiMessage::controllerEvent(1, 7, v), 300 + (i * 240));
    }
    const int length = 60000;
    for (const auto view : {
             mc::HostView::engineOnly,
             mc::HostView::row,
             mc::HostView::audioThread,
             mc::HostView::messageSet,
             mc::HostView::messageNotify,
         })
    {
        const mc::Settings s{.view = view};
        auto p = mc::makeProcessor(1, block);
        mc::MidiFront rec{*p, manualMap(), s};
        const auto recorded =
            mc::render(rec, *p, script, mc::Render{.length = length, .block = block, .timerEvery = 1440});
        const auto lane = rec.notifications();
        auto q = mc::makeProcessor(1, block);
        mc::MidiFront play{*q, manualMap(), s};
        const auto played = mc::render(play, *q, script,
                                       mc::Render{.length = length, .block = block, .lane = lane, .timerEvery = 1440});
        const auto onAudio = std::ranges::count_if(lane, [](const mc::Notification& n) { return n.audioThread; });
        std::cout << "| " << viewName(view) << " | " << lane.size() << " | " << onAudio << " | "
                  << differenceDb(recorded, played) << " |\n";
    }
}

void raceTable()
{
    std::cout << "\n### The timer against the audio thread\n\n";
    std::cout << "Blocks of 16 samples, a CC on Mix A in each, the timer running on another thread; after the last "
                 "CC and the timer's last pass, the row against the last CC's value.\n\n";
    std::cout << "| View | Runs | Rows left at a stale value |\n|---|---|---|\n";
    const auto mix = mc::rowIndex("mix.a");
    for (const auto view : {mc::HostView::messageSet, mc::HostView::messageNotify})
    {
        constexpr int runs = 200;
        int stale = 0;
        for (int run = 0; run < runs; ++run)
        {
            auto p = mc::makeProcessor(1, 16);
            mc::MidiFront front{*p, manualMap(), mc::Settings{.view = view}};
            std::atomic<bool> done{false};
            std::thread timer{[&]
                              {
                                  while (!done.load(std::memory_order_acquire))
                                  {
                                      front.timer();
                                  }
                              }};
            juce::AudioBuffer<float> buffer(2, 16);
            juce::MidiBuffer midi;
            int last = 0;
            for (int i = 0; i < 400; ++i)
            {
                midi.clear();
                last = (i * 7) % 128;
                midi.addEvent(juce::MidiMessage::controllerEvent(1, 8, last), 0);
                front.processBlock(buffer, midi);
            }
            done.store(true, std::memory_order_release);
            timer.join();
            front.timer();
            const float expected = mc::hostValueOf(rows()[mix], last, mc::Settings{});
            stale += sameBits(p->parameter(mix).getValue(), expected) ? 0 : 1;
        }
        std::cout << "| " << viewName(view) << " | " << runs << " | " << stale << " |\n";
    }
}

void costTable()
{
    std::cout << "\n### Cost (per block of 512, median of 2000, interleaved)\n\n| Block | The CCs ignored (as MIDI) | "
                 "The same moves as host points | Through the front | The front's own part |\n|---|---|---|---|---|\n";
    for (const int ccs : {0, 16, 64})
    {
        juce::MidiBuffer m;
        std::vector<mc::Notification> moves;
        for (int i = 0; i < ccs; ++i)
        {
            const int number = 72 + (i % 3);
            const int value = (i * 11) % 128;
            m.addEvent(juce::MidiMessage::controllerEvent(1, number, value), i * 7);
            const auto r = mc::rowIndex(ccRow(number));
            const mc::Notification move{
                .sample = std::int64_t{i} * 7,
                .row = r,
                .value = mc::hostValueOf(rows()[r], value, mc::Settings{}),
            };
            moves.push_back(move);
        }
        auto pa = mc::makeProcessor(1, block);
        auto pb = mc::makeProcessor(1, block);
        auto pc = mc::makeProcessor(1, block);
        mc::MidiFront fb{*pb, std::make_shared<mc::CcMap>(), mc::Settings{}};
        mc::MidiFront fc{*pc, manualMap(), mc::Settings{}};
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        const auto start = [&]
        {
            midi.clear();
            midi.addEvent(juce::MidiMessage::noteOn(1, 48, std::uint8_t{100}), 0);
        };
        start();
        pa->processBlock(buffer, midi);
        start();
        fb.processBlock(buffer, midi);
        start();
        fc.processBlock(buffer, midi);
        std::array<std::vector<double>, 3> times;
        for (int i = 0; i < 2000; ++i)
        {
            for (std::size_t k = 0; k < 3; ++k)
            {
                const auto t0 = std::chrono::steady_clock::now();
                if (k == 0)
                {
                    midi = m;
                    pa->processBlock(buffer, midi);
                }
                else if (k == 1)
                {
                    midi.clear();
                    for (const auto& mv : moves)
                    {
                        pb->hostPoint(static_cast<int>(mv.row), static_cast<int>(mv.sample), mv.value, 0);
                    }
                    for (const auto& mv : moves)
                    {
                        pb->parameter(mv.row).setValue(mv.value);
                    }
                    fb.processBlock(buffer, midi);
                }
                else
                {
                    midi = m;
                    fc.processBlock(buffer, midi);
                }
                times[k].push_back(
                    std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
            }
        }
        std::array<double, 3> median{};
        for (std::size_t k = 0; k < 3; ++k)
        {
            std::ranges::sort(times[k]);
            median[k] = times[k][times[k].size() / 2];
        }
        std::cout << "| " << ccs << " CCs | " << fixed(median[0], 1) << " us | " << fixed(median[1], 1) << " us | "
                  << fixed(median[2], 1) << " us | " << fixed(median[2] - median[1], 1) << " us |\n";
    }

    const auto map = manualMap();
    const auto text = map->toText();
    const auto t0 = std::chrono::steady_clock::now();
    mc::CcMap copy;
    for (int i = 0; i < 100; ++i)
    {
        copy.fromText(text);
    }
    const double parse =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 100.0;
    std::cout << "\nThe manual map as text: " << text.size() << " bytes, read back in " << fixed(parse, 1) << " us.\n";
}

} // namespace

TEST_CASE("MIDI control's measurements", "[.][midi-report]")
{
    std::cout << "## MIDI control: measurements\n";
    lawsTable();
    gmTable();
    takeoverTable();
    viewTable();
    raceTable();
    costTable();
    SUCCEED();
}
