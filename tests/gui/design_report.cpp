// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The design candidates' measurements (M1.11 task 2, stage 1;
// docs/gui/design.md), printed as the write-up's tables, and the sheets the
// owner compares, written as images outside the repo. Hidden: run in
// relwithdebinfo with
//   ANOESIS_DESIGN_FONTS=<folder of the candidate .ttf files> \
//   ANOESIS_DESIGN_OUT=<folder for the images> \
//   build/relwithdebinfo/tests/gui/anoesis_gui_tests_artefacts/RelWithDebInfo/anoesis_gui_tests
//   "[gui-design-report]"
// Without the fonts the system's are used; without the output folder no
// image is written.

#include "design_candidates.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{

namespace gd = anoesis::test::gui_design;
namespace headless = anoesis::gui::headless;

constexpr int repeats = 201;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

double medianMicros(const std::function<void()>& f)
{
    std::vector<double> t;
    t.reserve(repeats);
    for (int i = 0; i < repeats; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        f();
        const auto stop = std::chrono::steady_clock::now();
        t.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
    }
    std::ranges::nth_element(t, t.begin() + (repeats / 2));
    return t[repeats / 2];
}

/// The component drawn into an image of its size at a scale, by a renderer.
double drawMicros(juce::Component& c, float scale, bool software)
{
    const int w = juce::roundToInt(static_cast<float>(c.getWidth()) * scale);
    const int h = juce::roundToInt(static_cast<float>(c.getHeight()) * scale);
    juce::Image image = software ? juce::Image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType())
                                 : juce::Image(juce::Image::ARGB, w, h, true);
    return medianMicros(
        [&]
        {
            juce::Graphics g(image);
            g.addTransform(juce::AffineTransform::scale(scale));
            c.paintEntireComponent(g, false);
        });
}

gd::FontSet fonts()
{
    const auto dir = juce::SystemStats::getEnvironmentVariable("ANOESIS_DESIGN_FONTS", {});
    if (dir.isEmpty())
    {
        return {};
    }
    return gd::FontSet::load(juce::File(dir));
}

void writePng(const juce::Image& image, const juce::String& name)
{
    const auto dir = juce::SystemStats::getEnvironmentVariable("ANOESIS_DESIGN_OUT", {});
    if (dir.isEmpty())
    {
        return;
    }
    const auto file = juce::File(dir).getChildFile(name);
    (void)file.deleteFile();
    juce::FileOutputStream out(file);
    juce::PNGImageFormat png;
    if (out.openedOk())
    {
        (void)png.writeImageToStream(image, out);
    }
}

juce::String slug(const gd::Theme& t)
{
    return t.name.fromFirstOccurrenceOf(". ", false, false).toLowerCase();
}

std::size_t calls(const std::vector<gd::Call>& log)
{
    return log.size();
}

juce::ModifierKeys button(int flags)
{
    return juce::ModifierKeys(flags).withFlags(juce::ModifierKeys::leftButtonModifier);
}

} // namespace

TEST_CASE("Design candidates report", "[.][gui-design-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto set = fonts();
    const auto themes = gd::directions(set);
    const gd::Interaction settings;
    std::cout << "\nFonts: " << (set.loaded ? "the candidates" : "the system's") << "\n";

    // -- Table 1: contrast.
    std::cout << "\n### Table 1: contrast (WCAG 2.2; the minimum in brackets)\n\n| Pair |";
    for (const auto& t : themes)
    {
        std::cout << " " << t.name << " |";
    }
    std::cout << "\n|---|";
    for (std::size_t i = 0; i < themes.size(); ++i)
    {
        std::cout << "---|";
    }
    std::cout << "\n";
    const auto pairs0 = gd::contrastPairs(themes.front());
    for (std::size_t p = 0; p < pairs0.size(); ++p)
    {
        std::cout << "| " << pairs0[p].what << " (" << fixed(pairs0[p].minimum, 1) << ") |";
        for (const auto& t : themes)
        {
            const auto pair = gd::contrastPairs(t)[p];
            std::cout << " " << fixed(gd::contrast(pair.fore, pair.back), 2) << " |";
        }
        std::cout << "\n";
    }

    // -- Table 2: drawing.
    std::cout << "\n### Table 2: drawing one component into an image (µs; median of " << repeats
              << "; software renderer)\n\n| Component | Size |";
    for (const auto& t : themes)
    {
        std::cout << " " << t.name << " 1× | 2× |";
    }
    std::cout << "\n|---|---|";
    for (std::size_t i = 0; i < themes.size(); ++i)
    {
        std::cout << "---|---|";
    }
    std::cout << "\n";

    struct Built
    {
        std::unique_ptr<gd::DesignRows> rows;
        std::vector<std::unique_ptr<juce::Component>> parts;
    };
    const auto build = [&](const gd::Theme& t)
    {
        Built b;
        b.rows = std::make_unique<gd::DesignRows>(gd::toyControls());
        auto& rows = *b.rows;
        rows.setFromHost(gd::row::volume, 0.62f);
        b.parts.push_back(std::make_unique<gd::ThemedKnob>(rows, gd::row::volume, t, settings));
        b.parts.push_back(std::make_unique<gd::ThemedFader>(rows, gd::row::sustain, t, settings));
        b.parts.push_back(std::make_unique<gd::ThemedStepper>(rows, gd::row::wave, t, settings));
        b.parts.push_back(std::make_unique<gd::ThemedToggle>(rows, gd::row::retrig, t, settings));
        b.parts.push_back(std::make_unique<gd::ThemedMenuButton>(rows, gd::row::filterType, t, settings));
        b.parts.push_back(std::make_unique<gd::ThemedLcd>(
            t, "Delay", std::vector<gd::ThemedLcd::Line>{{.name = "Feedback", .value = "42 %"}}, 0, true));
        b.parts.push_back(std::make_unique<gd::ThemedMeter>(t, 0.5f, 0.6f, false, false));
        b.parts.push_back(std::make_unique<gd::ThemedKeyboard>(t, 5, std::vector<int>{24, 28}));
        b.parts.push_back(std::make_unique<gd::ThemedWheel>(t, "Mod", 0.3f, false));
        b.parts.push_back(std::make_unique<gd::WholePanel>(rows, t, settings));
        return b;
    };
    std::vector<Built> built;
    built.reserve(themes.size());
    for (const auto& t : themes)
    {
        built.push_back(build(t));
    }
    const std::vector<std::string> names{
        "knob",  "fader",       "stepper", "toggle", "menu button", "LCD (1 line)", "meter", "keyboard (5 octaves)",
        "wheel", "whole panel",
    };
    for (std::size_t c = 0; c < names.size(); ++c)
    {
        const auto& first = *built.front().parts[c];
        std::cout << "| " << names[c] << " | " << first.getWidth() << " × " << first.getHeight() << " |";
        for (auto& b : built)
        {
            std::cout << " " << fixed(drawMicros(*b.parts[c], 1.0f, true), 1) << " | "
                      << fixed(drawMicros(*b.parts[c], 2.0f, true), 1) << " |";
        }
        std::cout << "\n";
    }
    std::cout << "| whole panel, native renderer | |";
    for (auto& b : built)
    {
        std::cout << " " << fixed(drawMicros(*b.parts.back(), 1.0f, false), 1) << " | "
                  << fixed(drawMicros(*b.parts.back(), 2.0f, false), 1) << " |";
    }
    std::cout << "\n";

    // -- Table 3: the interaction on the toy model.
    std::cout << "\n### Table 3: a 100 px drag from 0 on a continuous control, and the pixels for the range\n\n"
              << "| Full drag (px) | 100 px | Shift ratio | 100 px with Shift | Shift's full range (px) |\n"
              << "|---|---|---|---|---|\n";
    for (const float px : {200.0f, 250.0f, 300.0f})
    {
        for (const float ratio : {0.25f, 0.1f})
        {
            gd::DesignRows rows(gd::toyControls());
            gd::Interaction s;
            s.dragPixels = px;
            s.fineRatio = ratio;
            rows.setFromHost(gd::row::volume, 0.0f);
            gd::Gesturer plain(rows, gd::row::volume, s);
            plain.press({0.0f, 100.0f}, button(0), {});
            plain.drag({0.0f, 0.0f}, button(0));
            plain.release();
            const float coarse = rows.value(gd::row::volume);
            rows.setFromHost(gd::row::volume, 0.0f);
            gd::Gesturer fine(rows, gd::row::volume, s);
            fine.press({0.0f, 100.0f}, button(juce::ModifierKeys::shiftModifier), {});
            fine.drag({0.0f, 0.0f}, button(juce::ModifierKeys::shiftModifier));
            fine.release();
            std::cout << "| " << fixed(px, 0) << " | " << fixed(coarse, 3) << " | 1/" << fixed(1.0f / ratio, 0) << " | "
                      << fixed(rows.value(gd::row::volume), 4) << " | " << fixed(px / ratio, 0) << " |\n";
        }
    }

    std::cout
        << "\n### Table 4: the pixels a stepped control needs for its first step and for its whole range\n\n"
        << "| Steps | Snapped from 250 px: first | whole | 16 px a step: first | whole |\n|---|---|---|---|---|\n";
    for (const std::size_t control :
         {gd::row::retrig, gd::row::filterType, gd::row::wave, gd::row::octave, gd::row::note})
    {
        const auto pixelsTo = [&](gd::SteppedDrag mode, bool whole)
        {
            gd::DesignRows rows(gd::toyControls());
            gd::Interaction s;
            s.stepped = mode;
            rows.setFromHost(control, 0.0f);
            gd::Gesturer g(rows, control, s);
            g.press({0.0f, 1000.0f}, button(0), {});
            for (int px = 1; px <= 1000; ++px)
            {
                g.drag({0.0f, 1000.0f - static_cast<float>(px)}, button(0));
                const float v = rows.value(control);
                if ((whole && v >= 1.0f) || (!whole && v > 0.0f))
                {
                    return px;
                }
            }
            return -1;
        };
        std::cout << "| " << gd::DesignRows(gd::toyControls()).steps(control) << " | "
                  << pixelsTo(gd::SteppedDrag::snap, false) << " | " << pixelsTo(gd::SteppedDrag::snap, true) << " | "
                  << pixelsTo(gd::SteppedDrag::pixelsPerStep, false) << " | "
                  << pixelsTo(gd::SteppedDrag::pixelsPerStep, true) << " |\n";
    }

    std::cout << "\n### Table 5: the calls each action sends, by when the gesture opens\n\n"
              << "| Action | Opened on the press | Opened on the first move |\n|---|---|---|\n";
    const auto count = [&](gd::GestureOpen open, const std::function<void(gd::ThemedKnob&)>& act)
    {
        gd::DesignRows rows(gd::toyControls());
        gd::Interaction s;
        s.open = open;
        gd::ThemedKnob knob(rows, gd::row::volume, themes.front(), s);
        rows.setFromHost(gd::row::volume, 0.3f);
        act(knob);
        return calls(rows.log);
    };
    const std::vector<std::pair<std::string, std::function<void(gd::ThemedKnob&)>>> actions{
        {"a click", [](gd::ThemedKnob& k) { headless::dragBy(k, {32.0f, 42.0f}, 0.0f, 0); }},
        {"a double-click", [](gd::ThemedKnob& k) { headless::doubleClick(k, {32.0f, 42.0f}); }},
        {"a drag of 40 px in 8 moves", [](gd::ThemedKnob& k) { headless::dragBy(k, {32.0f, 42.0f}, -40.0f, 8); }},
        {
            "a sideways drag (no change)",
            [](gd::ThemedKnob& k)
            {
                k.mouseDown(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {32.0f, 42.0f},
                                             button(0), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &k, &k, juce::Time(),
                                             {32.0f, 42.0f}, juce::Time(), 1, false));
                k.mouseUp(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {50.0f, 42.0f},
                                           juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &k, &k, juce::Time(),
                                           {32.0f, 42.0f}, juce::Time(), 1, true));
            },
        },
        {
            "a wheel's notch",
            [](gd::ThemedKnob& k)
            {
                juce::MouseWheelDetails w{};
                w.deltaY = 0.234375f;
                k.gestures().wheel(w);
            },
        },
        {"an arrow key", [](gd::ThemedKnob& k) { (void)k.gestures().key(juce::KeyPress(juce::KeyPress::upKey)); }},
    };
    for (const auto& [what, act] : actions)
    {
        std::cout << "| " << what << " | " << count(gd::GestureOpen::onPress, act) << " | "
                  << count(gd::GestureOpen::onFirstMove, act) << " |\n";
    }

    std::cout << "\n### Table 6: one wheel notch, as JUCE's Slider moves it and as the candidate does\n\n"
              << "| Platform | deltaY a notch | juce::Slider (0.15 × delta) | Candidate |\n|---|---|---|---|\n"
              << "| Windows (WHEEL_DELTA 120) | " << fixed(0.5 * 120.0 / 256.0, 4) << " | "
              << fixed(0.15 * 0.5 * 120.0 / 256.0 * 100.0, 2) << " % | " << fixed(settings.wheelNotch * 100.0f, 2)
              << " % |\n"
              << "| macOS, a wheel's line | " << fixed(10.0 / 256.0, 4) << " | "
              << fixed(0.15 * 10.0 / 256.0 * 100.0, 2) << " % | " << fixed(settings.wheelNotch * 100.0f, 2) << " % |\n";

    // -- The images.
    for (const auto& t : themes)
    {
        gd::DesignRows rows(gd::toyControls());
        gd::ComponentSheet sheet(rows, t, settings);
        writePng(headless::render(sheet, 2.0f), "sheet-" + slug(t) + ".png");
        gd::DesignRows panelRows(gd::toyControls());
        gd::WholePanel panel(panelRows, t, settings);
        writePng(headless::render(panel, 2.0f), "panel-" + slug(t) + ".png");
        writePng(headless::render(panel, 1.0f), "panel-" + slug(t) + "-1x.png");
    }
    SUCCEED();
}
