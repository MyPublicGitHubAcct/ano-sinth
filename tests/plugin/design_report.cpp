// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The design candidates on Brutalis's rows (M1.11 task 2, stage 1;
// docs/gui/design.md): whether every row's name and every value text it
// shows fit a 64-pixel control in each direction's type. Hidden: run in
// relwithdebinfo with
//   ANOESIS_DESIGN_FONTS=<folder of the candidate .ttf files> \
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[design-report]"

#include "../gui/design_candidates.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{

namespace gd = anoesis::test::gui_design;

constexpr float fit = 60.0f; // a 64-pixel control less its margins

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

struct Widest
{
    float width = 0.0f;
    juce::String text;
};

} // namespace

TEST_CASE("Design candidates on Brutalis's rows report", "[.][design-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto root = juce::File::createTempFile("brutalis-design");
    REQUIRE(root.createDirectory());
    brutalis::SettingsStore store(root.getChildFile("Brutalis.settings"));
    const brutalis::InstanceSettings settings;
    const brutalis::PluginProcessor::Options options{
        .seed = 3,
        .store = &store,
        .settings = settings,
    };
    const brutalis::PluginProcessor processor(options);
    const auto& rows = brutalis::parameterTable().rows;

    const auto dir = juce::SystemStats::getEnvironmentVariable("ANOESIS_DESIGN_FONTS", {});
    const gd::FontSet fonts = dir.isEmpty() ? gd::FontSet{} : gd::FontSet::load(juce::File(dir));
    std::cout << "\nFonts: " << (fonts.loaded ? "the candidates" : "the system's") << "; " << rows.size()
              << " rows; a fit is " << fixed(fit, 0) << " px\n\n"
              << "| Direction | Value text: rows over | widest | Name: rows over | widest |\n|---|---|---|---|---|\n";

    for (const auto& theme : gd::directions(fonts))
    {
        const auto valueFont = theme.valueFont();
        const auto captionFont = theme.captionFont();
        std::size_t valuesOver = 0;
        std::size_t namesOver = 0;
        Widest value;
        Widest name;
        for (std::size_t r = 0; r < rows.size(); ++r)
        {
            float rowWidest = 0.0f;
            juce::String rowText;
            for (int i = 0; i <= 400; ++i)
            {
                const auto t = processor.parameter(r).getText(static_cast<float>(i) / 400.0f, 64);
                const float w = juce::GlyphArrangement::getStringWidth(valueFont, t);
                if (w > rowWidest)
                {
                    rowWidest = w;
                    rowText = t;
                }
            }
            if (rowWidest > fit)
            {
                ++valuesOver;
            }
            if (rowWidest > value.width)
            {
                value = {.width = rowWidest, .text = juce::String(std::string(rows[r].name)) + ": " + rowText};
            }
            const auto caption = theme.caption(juce::String(std::string(rows[r].name)));
            const float n = juce::GlyphArrangement::getStringWidth(captionFont, caption);
            if (n > fit)
            {
                ++namesOver;
            }
            if (n > name.width)
            {
                name = {.width = n, .text = caption};
            }
        }
        std::cout << "| " << theme.name << " | " << valuesOver << " | " << fixed(value.width, 1) << " px (\""
                  << value.text << "\") | " << namesOver << " | " << fixed(name.width, 1) << " px (\"" << name.text
                  << "\") |\n";
    }
    (void)root.deleteRecursively();
    SUCCEED();
}
