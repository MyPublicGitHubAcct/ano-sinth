// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The prototype editor's measurements on the real processor (M1.11 task 1,
// stage 1; docs/gui/editor.md), printed as the write-up's tables. Hidden, and
// it opens windows (it needs a display): run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[editor-report]"

#include "editor_candidates.hpp"

#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace
{

namespace ed = anoesis::test::editor;
namespace gb = anoesis::test::gui_binding;

constexpr double rate = 48000.0;
constexpr int block = 64;
constexpr int windowMillis = 3000;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

template <typename F>
double medianMicros(int repeats, const F& f)
{
    std::vector<double> t;
    t.reserve(static_cast<std::size_t>(repeats));
    for (int i = 0; i < repeats; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        f(i);
        t.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
    }
    const auto mid = t.begin() + (repeats / 2);
    std::ranges::nth_element(t, mid);
    return *mid;
}

/// Runs the message loop for a time. JUCE's modal loops are off in the test
/// runners (JUCE_MODAL_LOOPS_PERMITTED), so on macOS this runs the main run
/// loop, which JUCE's message queue, timers and a window's drawing use.
/// Elsewhere it only waits (the window table is macOS's).
void runFor(int millis)
{
#ifdef __APPLE__
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, millis / 1000.0, 0U);
#else
    juce::Thread::sleep(millis);
#endif
}

/// The calling thread's CPU time in seconds (POSIX); 0 where there's none.
double threadCpu()
{
#if defined(__APPLE__) || defined(__linux__)
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_nsec) * 1e-9);
#else
    return 0.0;
#endif
}

/// The process's CPU time in seconds (POSIX); 0 where there's none.
double processCpu()
{
#if defined(__APPLE__) || defined(__linux__)
    timespec t{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_nsec) * 1e-9);
#else
    return 0.0;
#endif
}

struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-editor-report");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    Instance()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = 3,
            .store = store.get(),
            .settings = settings,
        };
        processor = std::make_unique<brutalis::PluginProcessor>(options);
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
};

enum class Load : std::uint8_t
{
    rest,       ///< no audio, no automation
    playing,    ///< a chord held, in real time (the meter and Voices move)
    fourSilent, ///< no audio, four rows far apart automated at 200 Hz
    fourRows,   ///< playing, and four rows far apart automated at 200 Hz
    automated,  ///< playing, and every row automated at 200 Hz
};

std::string_view loadName(Load l)
{
    switch (l)
    {
    case Load::rest:
        return "at rest";
    case Load::playing:
        return "playing a chord";
    case Load::fourSilent:
        return "silent, 4 rows automated";
    case Load::fourRows:
        return "playing, 4 rows automated";
    case Load::automated:
        return "playing, every row automated";
    }
    return "";
}

std::string_view refreshName(ed::Refresh r)
{
    switch (r)
    {
    case ed::Refresh::manual:
        return "manual";
    case ed::Refresh::timer30:
        return "timer, 30 Hz";
    case ed::Refresh::timer60:
        return "timer, 60 Hz";
    case ed::Refresh::vblank:
        return "vblank";
    }
    return "";
}

/// The editor in a window for windowMillis, under a load; prints one row.
void windowRow(ed::Refresh refresh, ed::Repaint how, Load load)
{
    const Instance inst;
    brutalis::PluginProcessor& p = *inst.processor;
    std::atomic<bool> stop{false};
    std::atomic<double> workerCpu{0.0};

    // The audio thread: a chord held, a block every 64 samples' time.
    std::thread audio;
    std::thread host;
    if (load != Load::rest && load != Load::fourSilent)
    {
        audio = std::thread(
            [&]
            {
                const double start = threadCpu();
                juce::AudioBuffer<float> buffer(2, block);
                juce::MidiBuffer midi;
                const auto period = std::chrono::duration<double>(block / rate);
                auto next = std::chrono::steady_clock::now();
                bool first = true;
                while (!stop.load())
                {
                    midi.clear();
                    if (first)
                    {
                        for (const int n : {48, 55, 60, 64})
                        {
                            midi.addEvent(juce::MidiMessage::noteOn(1, n, 0.8f), 0);
                        }
                        first = false;
                    }
                    p.processBlock(buffer, midi);
                    next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(period);
                    std::this_thread::sleep_until(next);
                }
                workerCpu.fetch_add(threadCpu() - start);
            });
    }
    if (load == Load::automated || load == Load::fourRows || load == Load::fourSilent)
    {
        host = std::thread(
            [&]
            {
                const double start = threadCpu();
                const std::size_t rows = brutalis::parameterTable().rows.size();
                int step = 0;
                while (!stop.load())
                {
                    const float v = static_cast<float>(step % 100) / 100.0f;
                    if (load != Load::automated)
                    {
                        // Far apart on the grid, so a gathered repaint's
                        // union covers most of it: its worst case.
                        for (const std::size_t r : {std::size_t{0}, rows / 3, (2 * rows) / 3, rows - 1})
                        {
                            p.parameter(r).setValue(v);
                        }
                    }
                    else
                    {
                        for (std::size_t r = 0; r < rows; ++r)
                        {
                            p.parameter(r).setValue(v);
                        }
                    }
                    ++step;
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                workerCpu.fetch_add(threadCpu() - start);
            });
    }

    ed::PrototypeEditor editor(p, refresh, how);
    juce::DocumentWindow window("Brutalis editor prototype", juce::Colours::black, 0);
    window.setUsingNativeTitleBar(true);
    window.setContentNonOwned(&editor, true);
    window.setVisible(true);

    // Let it open and draw once before measuring.
    runFor(500);
    const auto paintsBefore = [&]
    {
        std::size_t n = 0;
        for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
        {
            n += editor.knob(r).paints();
        }
        return n;
    };
    const std::size_t paints0 = paintsBefore();
    const std::size_t ticks0 = editor.ticks();
    const double tick0 = editor.tickSeconds();
    const double main0 = threadCpu();
    const double process0 = processCpu();
    const double worker0 = workerCpu.load();
    runFor(windowMillis);
    const double main1 = threadCpu();
    const double process1 = processCpu();
    stop.store(true);
    if (audio.joinable())
    {
        audio.join();
    }
    if (host.joinable())
    {
        host.join();
    }
    const double seconds = windowMillis / 1000.0;
    const double others = process1 - process0 - (workerCpu.load() - worker0) - (main1 - main0);
    const auto ticks = static_cast<double>(editor.ticks() - ticks0);
    std::cout << "| " << refreshName(refresh) << " | " << (how == ed::Repaint::each ? "each" : "gathered") << " | "
              << loadName(load) << " | " << fixed(ticks / seconds, 1) << " | "
              << fixed(1e6 * (editor.tickSeconds() - tick0) / std::max(1.0, ticks), 1) << " | "
              << fixed(static_cast<double>(paintsBefore() - paints0) / seconds, 0) << " | "
              << fixed(100.0 * (main1 - main0) / seconds, 1) << " | "
              << fixed(100.0 * std::max(0.0, others) / seconds, 1) << " |\n";
    window.setVisible(false);
    window.clearContentComponent();
}

/// How long the audio thread's take() takes while the message thread presses
/// and releases keys as fast as it can, over two seconds.
void keyboardRow(std::string_view name, ed::KeyboardInput& k)
{
    std::atomic<bool> stop{false};
    std::vector<double> takes;
    takes.reserve(4'000'000);
    std::thread audio(
        [&]
        {
            juce::MidiBuffer midi;
            midi.ensureSize(std::size_t{1} << 20U);
            while (!stop.load())
            {
                midi.clear();
                const auto start = std::chrono::steady_clock::now();
                k.take(midi, block);
                takes.push_back(
                    std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
            }
        });
    int refused = 0;
    int pressed = 0;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    int note = 0;
    while (std::chrono::steady_clock::now() < end)
    {
        if (k.press(36 + (note % 48), 0.7f))
        {
            ++pressed;
            k.release(36 + (note % 48));
        }
        else
        {
            ++refused;
        }
        k.retry();
        ++note;
    }
    stop.store(true);
    audio.join();
    std::ranges::sort(takes);
    const auto at = [&](double q)
    {
        return takes[static_cast<std::size_t>(q * static_cast<double>(takes.size() - 1))];
    };
    std::cout << "| " << name << " | " << pressed << " | " << refused << " | " << takes.size() << " | "
              << fixed(at(0.5), 2) << " | " << fixed(at(0.999), 2) << " | " << fixed(takes.back(), 1) << " |\n";
}

} // namespace

TEST_CASE("Editor report", "[.][editor-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const std::size_t rows = brutalis::parameterTable().rows.size();

    {
        const Instance inst;
        brutalis::PluginProcessor& p = *inst.processor;
        std::cout << "\n### Table 3: one tick of the prototype editor on the processor, no window (µs; median of "
                     "2001)\n\n";
        std::cout << "| Load | Tick |\n|---|---|\n";
        ed::PrototypeEditor editor(p, ed::Refresh::manual);
        const double rest = medianMicros(2001, [&](int /*i*/) { (void)editor.tick(); });
        const double moving = medianMicros(2001,
                                           [&](int i)
                                           {
                                               const float v = static_cast<float>(i % 100) / 100.0f;
                                               for (std::size_t r = 0; r < rows; ++r)
                                               {
                                                   p.parameter(r).setValue(v);
                                               }
                                               (void)editor.tick();
                                           });
        std::cout << "| at rest | " << fixed(rest, 2) << " |\n| every row changed (setting them included) | "
                  << fixed(moving, 2) << " |\n";
        // What a knob's paint spends on its text: the table's getText() for
        // every row, at a value each.
        const ed::ProcessorTable table(p);
        std::size_t characters = 0;
        const double texts = medianMicros(201,
                                          [&](int i)
                                          {
                                              const float v = static_cast<float>(i % 100) / 100.0f;
                                              for (std::size_t r = 0; r < rows; ++r)
                                              {
                                                  characters += table.text(r, v).size();
                                              }
                                          });
        std::cout << "| the text of every row (getText(), no tick; µs per row) | "
                  << fixed(texts / static_cast<double>(rows), 2) << " |\n";
        if (characters == 0)
        {
            std::cout << "(no text)\n";
        }

        std::cout << "\n### Table 4: building and drawing the whole editor (" << editor.getWidth() << " × "
                  << editor.getHeight() << ", " << rows << " knobs; median of 51)\n\n";
        std::cout << "| What | ms |\n|---|---|\n";
        const double build = medianMicros(51, [&](int /*i*/) { const ed::PrototypeEditor e(p, ed::Refresh::manual); });
        std::cout << "| construct (no window) | " << fixed(build / 1000.0, 2) << " |\n";
        for (const float scale : {1.0f, 2.0f})
        {
            for (const auto r : {gb::Renderer::native, gb::Renderer::software})
            {
                const double t = medianMicros(51, [&](int /*i*/) { (void)gb::render(editor, scale, r); });
                std::cout << "| draw whole at " << fixed(scale, 0) << "×, "
                          << (r == gb::Renderer::native ? "native" : "software") << " | " << fixed(t / 1000.0, 2)
                          << " |\n";
            }
        }
        // The knobs one by one, each into an image of its own: the knobs'
        // share of drawing the whole editor.
        for (const auto r : {gb::Renderer::native, gb::Renderer::software})
        {
            const double t = medianMicros(51,
                                          [&](int /*i*/)
                                          {
                                              for (std::size_t k = 0; k < rows; ++k)
                                              {
                                                  (void)gb::render(editor.knob(k), 1.0f, r);
                                              }
                                          });
            std::cout << "| the " << rows << " knobs one by one at 1×, "
                      << (r == gb::Renderer::native ? "native" : "software") << " | " << fixed(t / 1000.0, 2) << " |\n";
        }
        // The knobs' line of text alone, as each knob draws it (11 pt in
        // 48 px, centred, cut with an ellipsis when too wide): the table's
        // text, and a short number in its place as the toy model's.
        for (const bool real : {true, false})
        {
            const juce::Image image(juce::Image::ARGB, 48, 16, true);
            juce::Graphics g(image);
            g.setFont(juce::FontOptions(11.0f));
            const double t = medianMicros(51,
                                          [&](int /*i*/)
                                          {
                                              for (std::size_t r = 0; r < rows; ++r)
                                              {
                                                  const float v = p.parameter(r).value();
                                                  const juce::String text = real ? juce::String(table.text(r, v))
                                                                                 : juce::String(v * 10.0f, 2);
                                                  g.drawText(text, 0, 0, 48, 16, juce::Justification::centredTop);
                                              }
                                          });
            std::cout << "| the " << rows << " knobs' text alone at 1×, native, "
                      << (real ? "the table's text" : "a number like the toy's (\"5.00\")") << " | "
                      << fixed(t / 1000.0, 2) << " |\n";
        }
    }

    std::cout << "\n### Table 5: the editor in a window for " << windowMillis / 1000
              << " s (macOS; CPU as % of one core)\n\n";
    std::cout << "| Refresh | Repaint | Load | Ticks/s | µs per tick | Knob paints/s | Message thread CPU | Other "
                 "threads (less audio and host) |\n|---|---|---|---|---|---|---|---|\n";
    for (const auto r : {ed::Refresh::timer30, ed::Refresh::timer60, ed::Refresh::vblank})
    {
        for (const auto l : {Load::rest, Load::playing, Load::fourSilent, Load::fourRows, Load::automated})
        {
            windowRow(r, ed::Repaint::each, l);
        }
        // At rest and playing nothing repaints but the meter: only the
        // automated loads tell the two apart.
        for (const auto l : {Load::fourRows, Load::automated})
        {
            windowRow(r, ed::Repaint::gathered, l);
        }
    }

    std::cout << "\n### Table 6: the keyboard's way in, the message thread pressing keys as fast as it can for 2 s\n\n";
    std::cout << "| Way in | Keys pressed | Presses refused | Blocks taken | take() median (µs) | 99.9 % (µs) | "
                 "Longest (µs) |\n|---|---|---|---|---|---|---|\n";
    {
        const auto k = ed::stateKeyboard();
        keyboardRow("MidiKeyboardState (locked)", *k);
    }
    {
        const auto k = ed::collectorKeyboard(rate);
        keyboardRow("MidiMessageCollector (locked)", *k);
    }
    {
        const auto k = ed::fifoKeyboard(256);
        keyboardRow("lock-free queue of 256", *k);
    }
}
