// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The bindings' and the knob's costs (M1.11 task 1, stage 1;
// docs/gui/editor.md), printed as the write-up's tables. Hidden: run in
// relwithdebinfo with
//   build/relwithdebinfo/tests/gui/anoesis_gui_tests_artefacts/RelWithDebInfo/anoesis_gui_tests
//   "[gui-binding-report]"

#include "binding_candidates.hpp"

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace
{

namespace gb = anoesis::test::gui_binding;

constexpr std::size_t controls = 220; // Brutalis's rows
constexpr int repeats = 2001;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

/// The median of `repeats` timings of f, in microseconds.
template <typename F>
double medianMicros(const F& f)
{
    std::vector<double> t;
    t.reserve(repeats);
    for (int i = 0; i < repeats; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        f(i);
        const auto stop = std::chrono::steady_clock::now();
        t.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
    }
    std::ranges::nth_element(t, t.begin() + (repeats / 2));
    return t[repeats / 2];
}

template <typename B, typename Make>
void tickRow(std::string_view name, gb::ToyRows& rows, const Make& make)
{
    std::vector<std::unique_ptr<gb::Knob<B>>> owned;
    std::vector<gb::Knob<B>*> all;
    owned.reserve(controls);
    all.reserve(controls);
    for (std::size_t r = 0; r < controls; ++r)
    {
        owned.push_back(std::make_unique<gb::Knob<B>>(make(r)));
        all.push_back(owned.back().get());
    }
    const std::span<gb::Knob<B>* const> view(all);
    const double rest = medianMicros([&](int /*i*/) { (void)gb::tick(view, false); });
    const double moving = medianMicros(
        [&](int i)
        {
            const float v = static_cast<float>(i % 100) / 100.0f;
            for (std::size_t r = 0; r < controls; ++r)
            {
                rows.setFromHost(r, v);
            }
            (void)gb::tick(view, false);
        });
    std::cout << "| " << name << " | " << fixed(rest, 2) << " | " << fixed(1000.0 * rest / controls, 1) << " | "
              << fixed(moving, 2) << " |\n";
}

} // namespace

TEST_CASE("GUI binding report", "[.][gui-binding-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    gb::ToyRows rows(controls);
    const gb::ToyBindings b(rows);

    std::cout << "\n### Table 1: one tick over " << controls << " knobs, no window (µs; median of " << repeats
              << ")\n\n";
    std::cout << "| Binding | At rest | Per knob at rest (ns) | Every value changed |\n|---|---|---|---|\n";
    tickRow<gb::PerControl>("PerControl", rows, [&](std::size_t r) { return b.perControl(r); });
    tickRow<gb::Indexed>("Indexed", rows, [&](std::size_t r) { return b.indexed(r); });
    tickRow<gb::Closures>("Closures", rows, [&](std::size_t r) { return b.closures(r); });
    {
        std::vector<float> values(controls);
        const double bulk = medianMicros([&](int /*i*/) { b.table().values(values); });
        std::cout << "| Indexed, read in one call (no compare) | " << fixed(bulk, 2) << " | "
                  << fixed(1000.0 * bulk / controls, 1) << " | |\n";
    }
    std::cout << "\n(\"Every value changed\" includes setting the " << controls
              << " values; with no window, repaint() returns at once.)\n";

    std::cout << "\n### Table 2: drawing one knob (µs; median of " << repeats << ")\n\n";
    std::cout << "| Renderer | 1× | 2× | 220 knobs at 2× (ms) |\n|---|---|---|---|\n";
    gb::Knob<gb::Indexed> knob(b.indexed(5));
    for (const auto r : {gb::Renderer::native, gb::Renderer::software})
    {
        const auto at = [&](float scale)
        {
            const int w = juce::roundToInt(48.0f * scale);
            const int h = juce::roundToInt(64.0f * scale);
            juce::Image image = r == gb::Renderer::software
                                    ? juce::Image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType())
                                    : juce::Image(juce::Image::ARGB, w, h, true);
            return medianMicros(
                [&](int i)
                {
                    rows.setFromHost(5, static_cast<float>(i % 100) / 100.0f);
                    (void)knob.refresh();
                    juce::Graphics g(image);
                    g.addTransform(juce::AffineTransform::scale(scale));
                    knob.paintEntireComponent(g, false);
                });
        };
        const double one = at(1.0f);
        const double two = at(2.0f);
        std::cout << "| " << (r == gb::Renderer::native ? "native (CoreGraphics on macOS)" : "software (JUCE's)")
                  << " | " << fixed(one, 1) << " | " << fixed(two, 1) << " | "
                  << fixed(two * static_cast<double>(controls) / 1000.0, 2) << " |\n";
    }

    // Table 2 moves the value at every draw; a real editor's knobs mostly
    // sit still, many at an end of their range. One value each here.
    std::cout << "\n### Table 2b: drawing one knob at 1× held at one value (µs; median of " << repeats << ")\n\n";
    std::cout << "| Renderer | 0 | 0.001 | 0.25 | 0.5 | 1 |\n|---|---|---|---|---|---|\n";
    for (const auto r : {gb::Renderer::native, gb::Renderer::software})
    {
        juce::Image image = r == gb::Renderer::software
                                ? juce::Image(juce::Image::ARGB, 48, 64, true, juce::SoftwareImageType())
                                : juce::Image(juce::Image::ARGB, 48, 64, true);
        std::cout << "| " << (r == gb::Renderer::native ? "native" : "software");
        for (const float v : {0.0f, 0.001f, 0.25f, 0.5f, 1.0f})
        {
            rows.setFromHost(5, v);
            (void)knob.refresh();
            const double t = medianMicros(
                [&](int /*i*/)
                {
                    juce::Graphics g(image);
                    knob.paintEntireComponent(g, false);
                });
            std::cout << " | " << fixed(t, 1);
        }
        std::cout << " |\n";
    }
}
