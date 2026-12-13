// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 1, stage 1 (docs/gui/editor.md, "Native or WebView"): the same
// 220 toy knobs as native components or as a WebView page (JUCE 9.0.5's
// WebBrowserComponent with its native integration), each in a window, measured
// the same way. Not part of the build (the build turns JUCE_WEB_BROWSER off):
// built and run by try-webview.sh, macOS only.
//
// usage: webview_probe native|native-software|web
// Prints one line of key=value measurements.

#include "../binding_candidates.hpp"

#include <juce_gui_extra/juce_gui_extra.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace
{

namespace gb = anoesis::test::gui_binding;

constexpr std::size_t controls = 220;
constexpr int columns = 20;
constexpr int phaseMillis = 3000;

double threadCpu()
{
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_nsec) * 1e-9);
}

double processCpu()
{
    timespec t{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + (static_cast<double>(t.tv_nsec) * 1e-9);
}

/// A process seen by ps: its resident size (KiB) and CPU time (s).
struct Seen
{
    double rssKiB = 0.0;
    double cpu = 0.0;
    std::string command;
};

/// "[[dd-]hh:]mm:ss.ss" to seconds.
double psTime(const std::string& t)
{
    double total = 0.0;
    double unit = 1.0;
    std::string rest = t;
    double days = 0.0;
    if (const auto dash = rest.find('-'); dash != std::string::npos)
    {
        days = std::stod(rest.substr(0, dash));
        rest = rest.substr(dash + 1);
    }
    std::vector<std::string> parts;
    std::stringstream s(rest);
    for (std::string p; std::getline(s, p, ':');)
    {
        parts.push_back(p);
    }
    for (auto it = parts.rbegin(); it != parts.rend(); ++it)
    {
        total += std::stod(*it) * unit;
        unit *= 60.0;
    }
    return total + (days * 86400.0);
}

std::map<int, Seen> processes()
{
    juce::ChildProcess ps;
    std::map<int, Seen> out;
    if (!ps.start("ps -axo pid=,rss=,time=,comm="))
    {
        return out;
    }
    std::stringstream lines(ps.readAllProcessOutput().toStdString());
    for (std::string line; std::getline(lines, line);)
    {
        std::stringstream l(line);
        int pid = 0;
        double rss = 0.0;
        std::string time;
        std::string command;
        l >> pid >> rss >> time;
        std::getline(l, command);
        out[pid] = {.rssKiB = rss, .cpu = psTime(time), .command = command};
    }
    return out;
}

/// The WebKit helper processes that weren't there before the window opened.
std::vector<int> newWebKit(const std::set<int>& before)
{
    std::vector<int> out;
    for (const auto& [pid, seen] : processes())
    {
        if (!before.contains(pid) && seen.command.find("WebKit") != std::string::npos)
        {
            out.push_back(pid);
        }
    }
    return out;
}

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

// ---------------------------------------------------------------------------
// The native editor

class NativeKnobs final : public juce::Component
{
public:
    /// how: each knob repaints itself, or gathered (gb::tickGathered) with
    /// each changed knob repainting itself up to eachUpTo.
    enum class How : std::uint8_t
    {
        each,
        gathered,
    };
    /// cached: each knob keeps its drawing in an image
    /// (setBufferedToImage), so an unchanged knob inside a repainted area is
    /// copied, not drawn.
    NativeKnobs(const gb::ToyBindings& b, How h, std::size_t limit, bool cached) : how(h), eachUpTo(limit)
    {
        for (std::size_t r = 0; r < controls; ++r)
        {
            knobs.push_back(std::make_unique<gb::Knob<gb::Indexed>>(b.indexed(r)));
            pointers.push_back(knobs.back().get());
            knobs.back()->setBufferedToImage(cached);
            addAndMakeVisible(*knobs.back());
        }
        setSize(columns * 48, static_cast<int>((controls + columns - 1) / columns) * 64);
    }
    void resized() override
    {
        for (std::size_t i = 0; i < knobs.size(); ++i)
        {
            knobs[i]->setBounds(static_cast<int>(i % columns) * 48, static_cast<int>(i / columns) * 64, 48, 64);
        }
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff101214));
        painted = true;
    }
    void tick()
    {
        const std::span<gb::Knob<gb::Indexed>* const> all(pointers);
        if (how == How::each)
        {
            (void)gb::tick(all, false);
        }
        else
        {
            (void)gb::tickGathered(all, false, *this, eachUpTo);
        }
    }
    /// Every knob's paints, summed.
    [[nodiscard]] std::size_t paints() const
    {
        std::size_t n = 0;
        for (const auto& k : knobs)
        {
            n += k->paints();
        }
        return n;
    }
    bool painted = false;

private:
    How how;
    std::size_t eachUpTo;
    std::vector<std::unique_ptr<gb::Knob<gb::Indexed>>> knobs;
    std::vector<gb::Knob<gb::Indexed>*> pointers;
};

// ---------------------------------------------------------------------------
// The WebView editor

/// The page: 220 SVG knobs drawn as the native knob is (a body, a track, a
/// value arc, a pointer, a line of text), updated from the "values" event; a
/// vertical drag calls the native "set"; echo() times native round trips.
std::string page()
{
    return R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><style>
body{margin:0;background:#101214;display:grid;grid-template-columns:repeat(20,48px);font:11px sans-serif;color:#c8ccd0;user-select:none}
.k{width:48px;height:64px;text-align:center}
svg{display:block}
</style></head><body>
<script>
const n = 220, start = Math.PI * 1.25, sweep = Math.PI * 1.5, r = 17, c = 24;
const backend = window.__JUCE__.backend;
let nextId = 0; const pending = new Map();
backend.addEventListener("__juce__complete", p => { const f = pending.get(p.promiseId); if (f) { pending.delete(p.promiseId); f(p.result); } });
function call(name, ...params) { const id = nextId++; return new Promise(res => { pending.set(id, res); backend.emitEvent("__juce__invoke", {name, params, resultId: id}); }); }
function arc(a0, a1) {
  const x0 = c + r * Math.sin(a0), y0 = c - r * Math.cos(a0), x1 = c + r * Math.sin(a1), y1 = c - r * Math.cos(a1);
  return `M${x0} ${y0} A${r} ${r} 0 ${a1 - a0 > Math.PI ? 1 : 0} 1 ${x1} ${y1}`;
}
const knobs = [];
for (let i = 0; i < n; i++) {
  const d = document.createElement("div"); d.className = "k";
  d.innerHTML = `<svg width="48" height="48"><circle cx="24" cy="24" r="20" fill="#202428"/>`
    + `<path d="${arc(-start, -start + sweep)}" stroke="#3a4048" stroke-width="3" fill="none" stroke-linecap="round"/>`
    + `<path class="v" stroke="#e0a030" stroke-width="3" fill="none" stroke-linecap="round"/>`
    + `<line class="p" x1="24" y1="24" stroke="white" stroke-width="2"/></svg><div class="t"></div>`;
  document.body.appendChild(d);
  const k = {v: d.querySelector(".v"), p: d.querySelector(".p"), t: d.querySelector(".t"), value: -1};
  knobs.push(k);
  let y0 = 0, v0 = 0;
  d.addEventListener("pointerdown", e => { y0 = e.clientY; v0 = k.value; d.setPointerCapture(e.pointerId); call("begin", i); });
  d.addEventListener("pointermove", e => { if (d.hasPointerCapture(e.pointerId)) call("set", i, Math.min(1, Math.max(0, v0 - (e.clientY - y0) / 200))); });
  d.addEventListener("pointerup", () => call("end", i));
}
function show(i, v) {
  const k = knobs[i]; if (k.value === v) return; k.value = v;
  const a = -start + sweep * v;
  k.v.setAttribute("d", arc(-start, a));
  k.p.setAttribute("x2", c + (r - 5) * Math.sin(a)); k.p.setAttribute("y2", c - (r - 5) * Math.cos(a));
  k.t.textContent = (v * 10).toFixed(2);
}
backend.addEventListener("values", vs => { for (let i = 0; i < n; i++) show(i, vs[i]); });
async function echo(count) {
  const t0 = performance.now();
  for (let i = 0; i < count; i++) await call("echo", i);
  call("report", (performance.now() - t0) / count);
}
call("ready");
</script></body></html>)HTML";
}

class WebKnobs final : public juce::Component
{
public:
    explicit WebKnobs(gb::ToyRows& r)
        : rows(&r),
          browser(
              juce::WebBrowserComponent::Options{}
                  .withNativeIntegrationEnabled()
                  .withResourceProvider([](const juce::String& url) { return resource(url); })
                  .withNativeFunction("ready",
                                      [this](const juce::Array<juce::var>& /*a*/, auto complete)
                                      {
                                          ready = true;
                                          complete({});
                                      })
                  .withNativeFunction("echo", [](const juce::Array<juce::var>& a, auto complete) { complete(a[0]); })
                  .withNativeFunction("report",
                                      [this](const juce::Array<juce::var>& a, auto complete)
                                      {
                                          echoMillis = static_cast<double>(a[0]);
                                          complete({});
                                      })
                  .withNativeFunction("begin",
                                      [this](const juce::Array<juce::var>& a, auto complete)
                                      {
                                          rows->begin(static_cast<std::size_t>(static_cast<int>(a[0])));
                                          complete({});
                                      })
                  .withNativeFunction("set",
                                      [this](const juce::Array<juce::var>& a, auto complete)
                                      {
                                          rows->set(static_cast<std::size_t>(static_cast<int>(a[0])),
                                                    static_cast<float>(static_cast<double>(a[1])));
                                          complete({});
                                      })
                  .withNativeFunction("end",
                                      [this](const juce::Array<juce::var>& a, auto complete)
                                      {
                                          rows->end(static_cast<std::size_t>(static_cast<int>(a[0])));
                                          complete({});
                                      })),
          shown(controls, -1.0f)
    {
        addAndMakeVisible(browser);
        setSize(columns * 48, static_cast<int>((controls + columns - 1) / columns) * 64);
        browser.goToURL(juce::WebBrowserComponent::getResourceProviderRoot() + "index.html");
    }
    void resized() override
    {
        browser.setBounds(getLocalBounds());
    }
    /// The tick: the values, sent as one event when any changed.
    void tick()
    {
        bool changed = false;
        juce::Array<juce::var> values;
        values.ensureStorageAllocated(static_cast<int>(controls));
        for (std::size_t i = 0; i < controls; ++i)
        {
            const float v = rows->value(i);
            changed = changed || v != shown[i];
            shown[i] = v;
            values.add(v);
        }
        if (changed)
        {
            browser.emitEventIfBrowserIsVisible("values", values);
        }
    }
    void runEcho(int count)
    {
        browser.evaluateJavascript("echo(" + juce::String(count) + ")");
    }
    bool ready = false;
    double echoMillis = -1.0;

private:
    static std::optional<juce::WebBrowserComponent::Resource> resource(const juce::String& url)
    {
        if (url == "/" || url == "/index.html")
        {
            const auto text = page();
            return juce::WebBrowserComponent::Resource{
                .data = std::vector<std::byte>(reinterpret_cast<const std::byte*>(text.data()),
                                               reinterpret_cast<const std::byte*>(text.data() + text.size())),
                .mimeType = "text/html",
            };
        }
        return std::nullopt;
    }

    gb::ToyRows* rows;
    juce::WebBrowserComponent browser;
    std::vector<float> shown;
};

// ---------------------------------------------------------------------------

template <typename Editor>
int run(Editor& editor, gb::ToyRows& rows, const std::set<int>& before, std::string_view name, bool software)
{
    auto* mm = juce::MessageManager::getInstance();
    juce::DocumentWindow window("probe", juce::Colours::black, 0);
    window.setUsingNativeTitleBar(true);
    window.setContentNonOwned(&editor, true);

    const auto t0 = std::chrono::steady_clock::now();
    window.setVisible(true);
    if (software && window.getPeer() != nullptr)
    {
        // macOS's engines: 0 JUCE's software renderer, 1 CoreGraphics.
        window.getPeer()->setCurrentRenderingEngine(0);
    }
    const auto opened = [&]
    {
        if constexpr (requires { editor.ready; })
        {
            return editor.ready;
        }
        else
        {
            return editor.painted;
        }
    };
    while (!opened() && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(20))
    {
        mm->runDispatchLoopUntil(1);
    }
    const double openMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    // The refresh at 30 Hz, and the values moving (or not) at 30 Hz.
    std::size_t moving = 0; // rows moving
    int step = 0;
    juce::TimedCallback refresh(
        [&]
        {
            if (moving > 0)
            {
                const float v = static_cast<float>(step++ % 100) / 100.0f;
                if (moving == 4)
                {
                    // Far apart on the grid, as in the editor report's table 5.
                    for (const std::size_t r : {std::size_t{0}, controls / 3, (2 * controls) / 3, controls - 1})
                    {
                        rows.setFromHost(r, v);
                    }
                }
                else
                {
                    for (std::size_t r = 0; r < moving; ++r)
                    {
                        rows.setFromHost(r, v);
                    }
                }
            }
            editor.tick();
        });
    refresh.startTimerHz(30);
    mm->runDispatchLoopUntil(1000);

    const auto paintsNow = [&]
    {
        if constexpr (requires { editor.paints(); })
        {
            return static_cast<double>(editor.paints());
        }
        else
        {
            return 0.0;
        }
    };
    const auto measure = [&](std::size_t move)
    {
        moving = move;
        const double paints0 = paintsNow();
        const auto helpers0 = processes();
        const double main0 = threadCpu();
        const double proc0 = processCpu();
        mm->runDispatchLoopUntil(phaseMillis);
        const double main1 = threadCpu();
        const double proc1 = processCpu();
        const auto helpers1 = processes();
        double helperCpu = 0.0;
        for (const int pid : newWebKit(before))
        {
            if (helpers0.contains(pid) && helpers1.contains(pid))
            {
                helperCpu += helpers1.at(pid).cpu - helpers0.at(pid).cpu;
            }
        }
        const double s = phaseMillis / 1000.0;
        return std::array<double, 4>{100.0 * (main1 - main0) / s, 100.0 * (proc1 - proc0) / s, 100.0 * helperCpu / s,
                                     (paintsNow() - paints0) / s};
    };
    const auto rest = measure(0);
    const auto four = measure(4);
    const auto move = measure(controls);
    refresh.stopTimer();

    double helperRss = 0.0;
    const auto now = processes();
    for (const int pid : newWebKit(before))
    {
        helperRss += now.at(pid).rssKiB;
    }
    const double ownRss = now.contains(static_cast<int>(getpid())) ? now.at(static_cast<int>(getpid())).rssKiB : 0.0;

    double echoMs = -1.0;
    if constexpr (requires { editor.echoMillis; })
    {
        editor.runEcho(1000);
        const auto e0 = std::chrono::steady_clock::now();
        while (editor.echoMillis < 0.0 && std::chrono::steady_clock::now() - e0 < std::chrono::seconds(20))
        {
            mm->runDispatchLoopUntil(5);
        }
        echoMs = editor.echoMillis;
    }

    // JUCE's option to draw each dirty area on its own (a Metal layer on
    // macOS), set by try-webview.sh's second build.
    const std::string_view build = JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS != 0 ? "+multiple" : "";
    std::cout << name << build << " open_ms=" << fixed(openMs, 0) << " rest_main=" << fixed(rest[0], 1)
              << " rest_process=" << fixed(rest[1], 1) << " rest_helpers=" << fixed(rest[2], 1)
              << " four_main=" << fixed(four[0], 1) << " four_process=" << fixed(four[1], 1)
              << " four_helpers=" << fixed(four[2], 1) << " four_paints_s=" << fixed(four[3], 0)
              << " moving_main=" << fixed(move[0], 1) << " moving_process=" << fixed(move[1], 1)
              << " moving_helpers=" << fixed(move[2], 1) << " moving_paints_s=" << fixed(move[3], 0)
              << " rss_MiB=" << fixed(ownRss / 1024.0, 1) << " helpers_rss_MiB=" << fixed(helperRss / 1024.0, 1)
              << " helpers=" << newWebKit(before).size() << " echo_ms=" << fixed(echoMs, 3) << "\n";
    window.setVisible(false);
    window.clearContentComponent();
    return 0;
}

} // namespace

int main(int argc, char* argv[]) // NOLINT(misc-const-correctness)
{
    const std::vector<std::string> args(argv, argv + argc);
    const std::set<std::string> modes{"native",
                                      "native-gathered",
                                      "native-limited",
                                      "native-cached",
                                      "native-gathered-cached",
                                      "native-limited-cached",
                                      "native-software",
                                      "web"};
    if (args.size() != 2 || !modes.contains(args[1]))
    {
        std::cerr << "usage: webview_probe native[-gathered|-limited][-cached]|native-software|web\n";
        return 2;
    }
    const juce::ScopedJuceInitialiser_GUI juce;
    std::set<int> before;
    for (const auto& [pid, seen] : processes())
    {
        before.insert(pid);
    }
    gb::ToyRows rows(controls);
    const gb::ToyBindings bindings(rows);
    if (args[1] != "web")
    {
        // limited: up to 16 changed knobs repaint themselves, more are gathered.
        const auto has = [&](std::string_view part)
        {
            return args[1].find(part) != std::string::npos;
        };
        const auto how = has("-gathered") || has("-limited") ? NativeKnobs::How::gathered : NativeKnobs::How::each;
        NativeKnobs editor(bindings, how, has("-limited") ? 16 : 0, has("-cached"));
        return run(editor, rows, before, args[1], args[1] == "native-software");
    }
    WebKnobs editor(rows);
    return run(editor, rows, before, args[1], false);
}
