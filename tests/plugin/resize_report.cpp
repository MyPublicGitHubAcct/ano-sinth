// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Resizing and high DPI on Brutalis (M1.11 task 3, stage 1;
// docs/gui/resizing.md): the whole editor drawn at each scale, its layout's
// cost, the embedded type at fractional scales, and the scales that fit
// common displays. Hidden: run in relwithdebinfo with
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[resize-report]"

#include "brutalis_theme.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{

namespace headless = anoesis::gui::headless;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

double medianMicros(int repeats, const std::function<void()>& f)
{
    std::vector<double> t;
    t.reserve(static_cast<std::size_t>(repeats));
    for (int i = 0; i < repeats; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        f();
        const auto stop = std::chrono::steady_clock::now();
        t.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
    }
    std::ranges::nth_element(t, t.begin() + (repeats / 2));
    return t[static_cast<std::size_t>(repeats / 2)];
}

double drawMillis(juce::Component& c, float scale, bool software)
{
    const int w = juce::roundToInt(static_cast<float>(c.getWidth()) * scale);
    const int h = juce::roundToInt(static_cast<float>(c.getHeight()) * scale);
    juce::Image image = software ? juce::Image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType())
                                 : juce::Image(juce::Image::ARGB, w, h, true);
    return medianMicros(21,
                        [&]
                        {
                            juce::Graphics g(image);
                            g.addTransform(juce::AffineTransform::scale(scale));
                            c.paintEntireComponent(g, false);
                        }) /
           1000.0;
}

struct Ink
{
    int left = 0;
    int right = -1; ///< none
    int pixels = 0; ///< pixels with any ink
    int solid = 0;  ///< pixels at 90 % of full ink or more
};

/// Text drawn in a font on the panel at a scale, through a transform, and
/// where its ink is.
Ink inkOf(const anoesis::gui::Theme& t, const juce::Font& font, const juce::String& text, float scale)
{
    const int w = juce::roundToInt(160.0f * scale);
    const int h = juce::roundToInt(30.0f * scale);
    const juce::Image image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    {
        juce::Graphics g(image);
        g.fillAll(t.colour.panel);
        g.addTransform(juce::AffineTransform::scale(scale));
        g.setColour(t.colour.value);
        g.setFont(font);
        g.drawText(text, juce::Rectangle<float>(4.0f, 4.0f, 152.0f, 22.0f), juce::Justification::centredLeft, false);
    }
    const double back = t.colour.panel.getPerceivedBrightness();
    const double span = back - static_cast<double>(t.colour.value.getPerceivedBrightness());
    Ink ink;
    ink.left = w;
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const double cover = (back - static_cast<double>(image.getPixelAt(x, y).getPerceivedBrightness())) / span;
            if (cover > 0.05)
            {
                ++ink.pixels;
                ink.left = std::min(ink.left, x);
                ink.right = std::max(ink.right, x);
                if (cover >= 0.9)
                {
                    ++ink.solid;
                }
            }
        }
    }
    return ink;
}

struct Display
{
    const char* name;
    int width; ///< in the system's points (macOS) or at its scaling (Windows)
    int height;
};

} // namespace

TEST_CASE("Resizing on Brutalis report", "[.][resize-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto root = juce::File::createTempFile("brutalis-resize");
    REQUIRE(root.createDirectory());
    {
        brutalis::SettingsStore store(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        brutalis::PluginProcessor processor({.seed = 3, .store = &store, .settings = settings});
        processor.setRateAndBufferSizeDetails(48000.0, 256);
        processor.prepareToPlay(48000.0, 256);
        const std::unique_ptr<juce::AudioProcessorEditor> made(processor.createEditorAndMakeActive());
        REQUIRE(made != nullptr);
        auto* editor = dynamic_cast<brutalis::PluginEditor*>(made.get());
        REQUIRE(editor != nullptr);
        (void)editor->tick();

        const std::vector<float> scales{1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};
        std::cout << "\n### Table D: Brutalis's whole editor (" << editor->getWidth() << " x " << editor->getHeight()
                  << ", " << editor->controlCount()
                  << " controls, the keyboard shown) drawn at a scale (ms; median of 21)\n\n"
                  << "| Scale | Pixels | Software | Native |\n|---|---|---|---|\n";
        for (const float s : scales)
        {
            const auto pixels = static_cast<double>(editor->getWidth()) * static_cast<double>(editor->getHeight()) *
                                static_cast<double>(s * s);
            std::cout << "| " << fixed(s * 100.0, 0) << " % | " << fixed(pixels / 1.0e6, 2) << " M | "
                      << fixed(drawMillis(*editor, s, true), 1) << " | " << fixed(drawMillis(*editor, s, false), 1)
                      << " |\n";
        }

        // The editor under a transform, as the toy's frame holds its design,
        // against the editor drawn at a density: the same pixels?
        {
            juce::Component holder;
            holder.addAndMakeVisible(*editor);
            const float s = 1.5f;
            editor->setTransform(juce::AffineTransform::scale(s));
            holder.setSize(juce::roundToInt(static_cast<float>(editor->getWidth()) * s),
                           juce::roundToInt(static_cast<float>(editor->getHeight()) * s));
            const auto zoomed = headless::render(holder);
            editor->setTransform({});
            holder.removeChildComponent(editor);
            const auto atDensity = headless::render(*editor, s);
            std::cout << "\nThe editor at 150 % under a transform against the editor at a density of 1.5: "
                      << headless::differingPixels(zoomed, atDensity) << " pixels differ of "
                      << (zoomed.getWidth() * zoomed.getHeight()) << ".\n";
        }

        // A reflow places every control at new bounds on each step of a drag;
        // a transform sets one. The placeholder's resized() always gives the
        // same bounds (JUCE then does nothing), so every control is moved by
        // a pixel and back instead.
        {
            bool moved = false;
            const double each =
                medianMicros(201,
                             [&]
                             {
                                 moved = !moved;
                                 const int d = moved ? 1 : -1;
                                 for (std::size_t i = 0; i < editor->controlCount(); ++i)
                                 {
                                     auto& c = editor->control(i);
                                     c.setBounds(c.getBounds().translated(d, 0).withWidth(c.getWidth() + d));
                                 }
                             });
            juce::Component holder;
            bool zoomed = false;
            const double one =
                medianMicros(201,
                             [&]
                             {
                                 zoomed = !zoomed;
                                 holder.setTransform(juce::AffineTransform::scale(zoomed ? 1.25f : 1.0f));
                             });
            std::cout << "\n### Table E: meeting a new size without drawing (µs; median of 201)\n\n"
                      << "| What | µs |\n|---|---|\n"
                      << "| " << editor->controlCount() << " controls moved and resized (a reflow's step) | "
                      << fixed(each, 1) << " |\n"
                      << "| one transform set (a transform's step) | " << fixed(one, 2) << " |\n";
        }

        const auto theme = brutalis::brutalisTheme();
        std::cout << "\n### Table F: the embedded type through a transform at a scale (IBM Plex; the panel's "
                     "colours)\n\n"
                  << "| Text | Scale | Ink width (px) | Against 100 % times the scale | Ink pixels at 90 % or "
                     "more |\n|---|---|---|---|---|\n";
        struct Sample
        {
            const char* what;
            juce::Font font;
            juce::String text;
        };
        const std::vector<Sample> samples{
            {.what = "caption", .font = theme.captionFont(), .text = "Resonance"},
            {.what = "value", .font = theme.valueFont(), .text = "12.3 kHz"},
        };
        for (const auto& sample : samples)
        {
            const auto one = inkOf(theme, sample.font, sample.text, 1.0f);
            const double oneWidth = one.right - one.left + 1;
            for (const float s : {0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f})
            {
                const auto ink = inkOf(theme, sample.font, sample.text, s);
                const double width = ink.right - ink.left + 1;
                std::cout << "| " << sample.what << " (" << fixed(sample.font.getHeight(), 1) << " px) \""
                          << sample.text << "\" | " << fixed(s * 100.0, 0) << " % | " << fixed(width, 0) << " | "
                          << fixed(width / (oneWidth * s), 3) << " | "
                          << fixed(100.0 * ink.solid / std::max(1, ink.pixels), 0) << " % |\n";
            }
        }

        const std::vector<Display> displays{
            {.name = "1280 x 800 (13\" laptop, default)", .width = 1280, .height = 800},
            {.name = "1440 x 900 (13\" laptop, more space)", .width = 1440, .height = 900},
            {.name = "1512 x 982 (14\" laptop)", .width = 1512, .height = 982},
            {.name = "1920 x 1080 at 100 %", .width = 1920, .height = 1080},
            {.name = "1920 x 1080 at 125 % (1536 x 864)", .width = 1536, .height = 864},
            {.name = "1920 x 1080 at 150 % (1280 x 720)", .width = 1280, .height = 720},
            {.name = "2560 x 1440 at 100 %", .width = 2560, .height = 1440},
            {.name = "3840 x 2160 at 150 % (2560 x 1440)", .width = 2560, .height = 1440},
            {.name = "3840 x 2160 at 200 % (1920 x 1080)", .width = 1920, .height = 1080},
        };
        const std::vector<float> steps{0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};
        // A host's window, its title and the system's bars take some height.
        constexpr int chrome = 100;
        const int w = editor->getWidth();
        const int h = editor->getHeight();
        std::cout << "\n### Table G: the largest scale at which the placeholder editor (" << w << " x " << h
                  << " with the keyboard) fits a display, less " << chrome
                  << " px of height for the host's and the system's bars\n\n"
                  << "| Display | Fits up to | Largest step |\n|---|---|---|\n";
        for (const auto& d : displays)
        {
            const float most = std::min(static_cast<float>(d.width) / static_cast<float>(w),
                                        static_cast<float>(d.height - chrome) / static_cast<float>(h));
            float step = 0.0f;
            for (const float s : steps)
            {
                if (s <= most + 1e-6f)
                {
                    step = s;
                }
            }
            std::cout << "| " << d.name << " | " << fixed(most * 100.0, 0) << " % | "
                      << (step > 0.0f ? fixed(step * 100.0, 0) + " %" : std::string("none")) << " |\n";
        }

        processor.editorBeingDeleted(editor);
    }
    (void)root.deleteRecursively();
}
