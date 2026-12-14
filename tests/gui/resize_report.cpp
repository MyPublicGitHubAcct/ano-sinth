// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The resizing candidates' measurements on the toy design (M1.11 task 3,
// stage 1; docs/gui/resizing.md), printed as the write-up's tables, and the
// crops the owner compares, written as images outside the repo. Hidden: run
// in relwithdebinfo with
//   ANOESIS_RESIZE_OUT=<folder for the images> \
//   build/relwithdebinfo/tests/gui/anoesis_gui_tests_artefacts/RelWithDebInfo/anoesis_gui_tests
//   "[gui-resize-report]"
// Without the output folder no image is written.

#include "resize_candidates.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace
{

namespace gr = anoesis::test::gui_resize;
namespace toy = anoesis::test::gui_toy;
namespace headless = anoesis::gui::headless;

constexpr int repeats = 101;
const std::vector<float> scales{1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};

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

/// The frame drawn whole into an image of its own size, by a renderer.
double drawMicros(juce::Component& c, bool software)
{
    juce::Image image =
        software ? juce::Image(juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType())
                 : juce::Image(juce::Image::ARGB, c.getWidth(), c.getHeight(), true);
    return medianMicros(
        [&]
        {
            juce::Graphics g(image);
            c.paintEntireComponent(g, false);
        });
}

/// A horizontal rule drawn across an image of the panel's colour at a scale:
/// under the scale as a transform (at y = `at` and its width in the design's
/// pixels), or snapped (its top and height rounded to the image's pixels, at
/// least one).
juce::Image rule(const anoesis::gui::Theme& t, float scale, float width, float at, bool snapped)
{
    const int h = juce::roundToInt(30.0f * scale);
    juce::Image image(juce::Image::ARGB, 40, h, true, juce::SoftwareImageType());
    juce::Graphics g(image);
    g.fillAll(t.colour.panel);
    g.setColour(t.colour.panelEdge);
    if (snapped)
    {
        const int top = juce::roundToInt(at * scale);
        const int rows = std::max(1, juce::roundToInt(width * scale));
        g.fillRect(0, top, 40, rows);
    }
    else
    {
        g.addTransform(juce::AffineTransform::scale(scale));
        g.fillRect(juce::Rectangle<float>(0.0f, at, 40.0f / scale, width));
    }
    return image;
}

struct RuleSeen
{
    int rows = 0;          ///< rows with any of the rule in them
    int partial = 0;       ///< rows the rule only partly covers (an edge anti-aliased)
    double ink = 0.0;      ///< the rule's coverage summed down a column, in rows
    double darkest = 0.0;  ///< its darkest row's coverage, 0-1
    double contrast = 1.0; ///< that row's colour against the panel (WCAG)
};

RuleSeen look(const juce::Image& image, const anoesis::gui::Theme& t)
{
    RuleSeen r;
    const auto panel = t.colour.panel;
    const auto edge = t.colour.panelEdge;
    const double span = std::abs(static_cast<double>(edge.getPerceivedBrightness()) -
                                 static_cast<double>(panel.getPerceivedBrightness()));
    juce::Colour darkestColour = panel;
    for (int y = 0; y < image.getHeight(); ++y)
    {
        const auto c = image.getPixelAt(20, y);
        const double cover = std::abs(static_cast<double>(c.getPerceivedBrightness()) -
                                      static_cast<double>(panel.getPerceivedBrightness())) /
                             span;
        if (cover > 0.02)
        {
            ++r.rows;
            if (cover < 0.95)
            {
                ++r.partial;
            }
        }
        r.ink += cover;
        if (cover > r.darkest)
        {
            r.darkest = cover;
            darkestColour = c;
        }
    }
    r.contrast = anoesis::gui::contrast(darkestColour, panel);
    return r;
}

void writePng(const juce::Image& image, const juce::String& name)
{
    const auto folder = juce::SystemStats::getEnvironmentVariable("ANOESIS_RESIZE_OUT", {});
    if (folder.isEmpty())
    {
        return;
    }
    const juce::File dir(folder);
    (void)dir.createDirectory();
    const auto file = dir.getChildFile(name);
    (void)file.deleteFile();
    juce::FileOutputStream out(file);
    juce::PNGImageFormat png;
    (void)png.writeImageToStream(image, out);
}

} // namespace

TEST_CASE("Resize candidates report", "[.][gui-resize-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    toy::ToyRows rows;
    const auto theme = toy::toyTheme();
    const gr::ScaleLimits upToThree{.minimum = 0.5f, .maximum = 3.0f, .steps = {}};
    gr::ResizableFrame transform(rows, theme, gr::Scaling::transform, gr::Sizing::aspect, upToThree);
    gr::ResizableFrame reflow(rows, theme, gr::Scaling::reflow, gr::Sizing::aspect, upToThree);

    std::cout << "\n### Table A: the toy design (560 x 260, 8 controls and the rest) drawn whole at a scale "
                 "(µs; median of "
              << repeats << ")\n\n"
              << "| Scale | Size | Transform, software | Reflow, software | Transform, native | Reflow, native | "
                 "Pixels differing |\n|---|---|---|---|---|---|---|\n";
    for (const float s : scales)
    {
        transform.setScale(s);
        reflow.setScale(s);
        const auto differing = headless::differingPixels(headless::render(transform), headless::render(reflow));
        std::cout << "| " << fixed(s * 100.0, 0) << " % | " << transform.getWidth() << " x " << transform.getHeight()
                  << " | " << fixed(drawMicros(transform, true), 0) << " | " << fixed(drawMicros(reflow, true), 0)
                  << " | " << fixed(drawMicros(transform, false), 0) << " | " << fixed(drawMicros(reflow, false), 0)
                  << " | " << differing << " of " << (transform.getWidth() * transform.getHeight()) << " |\n";
    }

    std::cout << "\n### Table B: meeting a new size, without drawing (µs; median of " << repeats
              << "; one resize, alternately to the scale and back to 100 %)\n\n"
              << "| Scale | Transform | Reflow |\n|---|---|---|\n";
    for (const float s : scales)
    {
        if (juce::exactlyEqual(s, 1.0f))
        {
            continue;
        }
        bool there = false;
        const auto alternate = [&](gr::ResizableFrame& f)
        {
            there = !there;
            f.setScale(there ? s : 1.0f);
        };
        const double t = medianMicros([&] { alternate(transform); });
        there = false;
        const double r = medianMicros([&] { alternate(reflow); });
        std::cout << "| " << fixed(s * 100.0, 0) << " % | " << fixed(t, 1) << " | " << fixed(r, 1) << " |\n";
    }

    std::cout << "\n### Table C: a horizontal rule at a scale, at 8 positions of the design (y = 10 to 17; the toy "
                 "theme's edge on its panel)\n\n"
              << "| Scale | Rule (px at 100 %) | Transform: rows | Transform: positions with a soft edge | Transform: "
                 "positions with no full row | Transform: the faintest such rule's darkest row, contrast | Snapped: "
                 "rows | Snapped: width drawn |\n|---|---|---|---|---|---|---|---|\n";
    for (const float w : {1.0f, 1.25f})
    {
        for (const float s : scales)
        {
            int fewest = 1000;
            int most = 0;
            int blurred = 0;
            int soft = 0;
            RuleSeen worst{.rows = 0, .partial = 0, .ink = 0.0, .darkest = 2.0, .contrast = 1.0};
            for (int k = 0; k < 8; ++k)
            {
                const auto a = look(rule(theme, s, w, 10.0f + static_cast<float>(k), false), theme);
                fewest = std::min(fewest, a.rows);
                most = std::max(most, a.rows);
                if (a.darkest < 0.95)
                {
                    ++blurred;
                }
                if (a.partial > 0)
                {
                    ++soft;
                }
                if (a.darkest < worst.darkest)
                {
                    worst = a;
                }
            }
            const auto b = look(rule(theme, s, w, 10.0f, true), theme);
            const auto span = [](int lo, int hi)
            {
                return lo == hi ? std::to_string(lo) : std::to_string(lo) + "-" + std::to_string(hi);
            };
            std::cout << "| " << fixed(s * 100.0, 0) << " % | " << fixed(w, 2) << " | " << span(fewest, most) << " | "
                      << soft << " of 8 | " << blurred << " of 8 | " << fixed(worst.darkest, 2) << ", "
                      << fixed(worst.contrast, 2) << ":1 | " << b.rows << " | " << fixed(b.ink, 2) << " of "
                      << fixed(w * s, 2) << " |\n";
        }
    }

    // The crops the owner compares: the oscillator's first knobs and the
    // stepper, at each scale, each way.
    for (const float s : {1.0f, 1.25f, 1.5f, 2.0f})
    {
        transform.setScale(s);
        reflow.setScale(s);
        const auto crop = gr::scaled({8, 8, 288, 130}, s);
        const auto name = juce::String(juce::roundToInt(s * 100.0f));
        writePng(headless::render(transform).getClippedImage(crop), "toy-" + name + "-transform.png");
        writePng(headless::render(reflow).getClippedImage(crop), "toy-" + name + "-reflow.png");
    }
    transform.setScale(1.0f);
    writePng(headless::render(transform), "toy-100-whole.png");
}
