// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The synth's layout candidates measured (M1.11 task 4, stage 1;
// docs/gui/layout.md): each candidate's size, the clicks to every item, what
// is shown at home, which captions and values fit their places, the cost of
// drawing it, the scales at which it fits common displays, and the cutoff's
// Hz texts; with the views the owner compares written as images outside the
// repo. Hidden: run in relwithdebinfo with
//   ANOESIS_LAYOUT_OUT=<folder for the images> \
//   build/relwithdebinfo/tests/plugin/brutalis_plugin_tests_artefacts/RelWithDebInfo/brutalis_plugin_tests
//   "[layout-report]"
// Stage 2's editor as built: "[layout-built-report]", the same way.

#include "layout_candidates.hpp"

#include "brutalis_theme.hpp"
#include "parameter_table.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{

namespace lc = brutalis::layout_candidates;
namespace headless = anoesis::gui::headless;

std::string fixed(double v, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << v;
    return s.str();
}

double drawMillis(juce::Component& c)
{
    std::vector<double> t;
    const juce::Image image(juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType());
    for (int i = 0; i < 21; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        {
            juce::Graphics g(image);
            c.paintEntireComponent(g, false);
        }
        const auto stop = std::chrono::steady_clock::now();
        t.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    }
    std::ranges::nth_element(t, t.begin() + 10);
    return t[10];
}

std::string_view groupName(brutalis::Group g)
{
    switch (g)
    {
    case brutalis::Group::oscillators:
        return "oscillators";
    case brutalis::Group::filters:
        return "filters";
    case brutalis::Group::envelopes:
        return "envelopes";
    case brutalis::Group::mixer:
        return "mixer";
    case brutalis::Group::modulation:
        return "modulation";
    case brutalis::Group::voicing:
        return "voicing";
    case brutalis::Group::arpeggiator:
        return "arpeggiator";
    case brutalis::Group::effects:
        return "effects";
    }
    return {};
}

/// The width a control gives its value's text, by its kind and size.
float valueRoom(const anoesis::gui::Control& c)
{
    const auto w = static_cast<float>(c.getWidth());
    switch (c.role())
    {
    case anoesis::gui::Control::Role::knob:
        return c.getWidth() < 40 ? 0.0f : w;
    case anoesis::gui::Control::Role::fader:
        return w;
    case anoesis::gui::Control::Role::stepper:
        return w - 22.0f;
    case anoesis::gui::Control::Role::menu:
        return c.getHeight() < 40 ? w - 19.0f : w - 23.0f;
    case anoesis::gui::Control::Role::toggle:
        return 0.0f;
    case anoesis::gui::Control::Role::selector:
        // One entry's share.
        return w / static_cast<float>(std::max(c.table().steps(c.index()), 2));
    }
    return w;
}

/// The texts a control can show: every step's, or 21 points of a
/// continuous range.
std::vector<juce::String> textsOf(const anoesis::gui::Control& c)
{
    std::vector<juce::String> all;
    const int steps = c.table().steps(c.index());
    const int n = steps > 1 ? steps : 21;
    for (int k = 0; k < n; ++k)
    {
        const float v = static_cast<float>(k) / static_cast<float>(n - 1);
        all.push_back(c.table().text(c.index(), v));
    }
    return all;
}

struct Fit
{
    int captions = 0;       ///< captions squeezed (to 80 % at most)
    int captionsCut = 0;    ///< captions that don't fit at 80 %
    int valuesSqueezed = 0; ///< controls with a text squeezed (to 75 % at most)
    int valuesCut = 0;      ///< controls with a text that doesn't fit at 75 %
    std::vector<std::string> cut;
};

Fit fitOf(const lc::CandidateView& view, const anoesis::gui::Theme& t)
{
    Fit f;
    const auto captionFont = t.captionFont();
    const auto valueFont = t.valueFont();
    for (const auto* c : view.placedControls())
    {
        const auto caption = t.caption(c->caption());
        const float room =
            static_cast<float>(c->getWidth()) - (c->role() == anoesis::gui::Control::Role::toggle ? 20.0f : 0.0f);
        if (caption.isNotEmpty())
        {
            const float w = juce::GlyphArrangement::getStringWidth(captionFont, caption);
            if (w > room / 0.8f)
            {
                ++f.captionsCut;
                f.cut.push_back("caption \"" + caption.toStdString() + "\" (" + fixed(w, 0) + " of " + fixed(room, 0) +
                                " px)");
            }
            else if (w > room)
            {
                ++f.captions;
            }
        }
        const float vroom = valueRoom(*c);
        if (vroom <= 0.0f)
        {
            continue;
        }
        float widest = 0.0f;
        juce::String widestText;
        for (const auto& s : textsOf(*c))
        {
            const float w = juce::GlyphArrangement::getStringWidth(valueFont, s);
            if (w > widest)
            {
                widest = w;
                widestText = s;
            }
        }
        if (widest > vroom / 0.75f)
        {
            ++f.valuesCut;
            f.cut.push_back(c->table().name(c->index()).toStdString() + ": \"" + widestText.toStdString() + "\" (" +
                            fixed(widest, 0) + " of " + fixed(vroom, 0) + " px)");
        }
        else if (widest > vroom)
        {
            ++f.valuesSqueezed;
            f.cut.push_back("squeezed: " + c->table().name(c->index()).toStdString() + ": \"" +
                            widestText.toStdString() + "\" (" + fixed(widest, 0) + " of " + fixed(vroom, 0) + " px)");
        }
    }
    return f;
}

struct Display
{
    const char* name;
    int width;
    int height;
};

void writeImage(lc::CandidateView& view, const juce::File& folder, const juce::String& name)
{
    if (folder == juce::File())
    {
        return;
    }
    const auto image = headless::render(view, 2.0f);
    const auto file = folder.getChildFile(name + ".png");
    (void)file.deleteFile();
    juce::FileOutputStream out(file);
    juce::PNGImageFormat png;
    (void)png.writeImageToStream(image, out);
}

} // namespace

TEST_CASE("The synth's layout candidates report", "[.][layout-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto root = juce::File::createTempFile("brutalis-layout");
    REQUIRE(root.createDirectory());
    const auto outDir = juce::SystemStats::getEnvironmentVariable("ANOESIS_LAYOUT_OUT", {});
    const juce::File out = outDir.isEmpty() ? juce::File() : juce::File(outDir);
    if (out != juce::File())
    {
        (void)out.createDirectory();
    }
    {
        brutalis::SettingsStore store(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        brutalis::PluginProcessor processor({.seed = 3, .store = &store, .settings = settings});
        processor.setRateAndBufferSizeDetails(48000.0, 256);
        processor.prepareToPlay(48000.0, 256);
        const auto theme = brutalis::brutalisTheme();

        std::cout << "\n### Table 1: each candidate's size at 100 % and what it shows at home\n\n"
                  << "| Candidate | With the keyboard | Without | Pages | Items shown at home (of "
                  << lc::editorItems().size()
                  << ") | Rows shown at home (of 220) | Components shown at home | "
                     "Drawn at home, software (ms; median of 21) |\n|---|---|---|---|---|---|---|---|\n";
        for (const auto c : lc::candidates)
        {
            const auto a = lc::arrange(c);
            lc::CandidateView view(processor, a);
            for (auto* control : view.placedControls())
            {
                (void)control->update();
            }
            std::cout << "| " << lc::nameOf(c) << " | " << a.size.x << " x " << a.size.y << " | " << a.size.x << " x "
                      << (a.size.y - a.keysHeight - 6) << " | " << a.pages.size() << " | " << lc::clicks(a).shownAtHome
                      << " | " << lc::clicks(a, lc::ItemKind::row).shownAtHome << " | " << view.shownCount() << " | "
                      << fixed(drawMillis(view), 1) << " |\n";
        }

        std::cout << "\n### Table 2: the clicks from home to each item\n\n"
                  << "| Candidate | What | 0 clicks | 1 | 2 | Mean | Most |\n|---|---|---|---|---|---|---|\n";
        for (const auto c : lc::candidates)
        {
            const auto a = lc::arrange(c);
            const auto line = [&](const char* what, const lc::Clicks& k)
            {
                std::cout << "| " << lc::nameOf(c) << " | " << what << " | " << k.items[0] << " | " << k.items[1]
                          << " | " << k.items[2] << " | " << fixed(k.mean, 2) << " | " << k.most << " |\n";
            };
            line("every item", lc::clicks(a));
            line("rows", lc::clicks(a, lc::ItemKind::row));
            line("menus", lc::clicks(a, lc::ItemKind::menu));
        }

        std::cout << "\n### Table 3: the rows by group, shown at home (of the group's rows)\n\n| Group | Rows |";
        for (const auto c : lc::candidates)
        {
            std::cout << " " << lc::nameOf(c) << " |";
        }
        std::cout << "\n|---|---|---|---|---|\n";
        {
            std::map<int, std::vector<std::size_t>> groups;
            const auto& rows = brutalis::parameterTable().rows;
            for (std::size_t i = 0; i < rows.size(); ++i)
            {
                groups[static_cast<int>(rows[i].group)].push_back(i);
            }
            for (const auto& [g, members] : groups)
            {
                std::cout << "| " << groupName(static_cast<brutalis::Group>(g)) << " | " << members.size() << " |";
                for (const auto c : lc::candidates)
                {
                    const auto a = lc::arrange(c);
                    int home = 0;
                    for (const auto r : members)
                    {
                        home += lc::clicksTo(a, rows[r].id) == 0 ? 1 : 0;
                    }
                    std::cout << " " << home << " |";
                }
                std::cout << "\n";
            }
        }

        std::cout << "\n### Table 4: captions and values against their places (Drafting's IBM Plex)\n\n"
                  << "| Candidate | Controls | Captions squeezed | Captions cut | Values squeezed | Values cut "
                     "|\n|---|---|---|---|---|---|\n";
        std::vector<std::string> cuts;
        for (const auto c : lc::candidates)
        {
            const lc::CandidateView view(processor, lc::arrange(c));
            const auto f = fitOf(view, theme);
            std::cout << "| " << lc::nameOf(c) << " | " << view.placedControls().size() << " | " << f.captions << " | "
                      << f.captionsCut << " | " << f.valuesSqueezed << " | " << f.valuesCut << " |\n";
            for (const auto& s : f.cut)
            {
                cuts.push_back(std::string(lc::nameOf(c)) + ": " + s);
            }
        }
        std::ranges::sort(cuts);
        for (const auto& s : cuts)
        {
            std::cout << "- " << s << "\n";
        }

        const std::vector<Display> displays{
            {.name = "1280 x 800 (13\" laptop)", .width = 1280, .height = 800},
            {.name = "1440 x 900", .width = 1440, .height = 900},
            {.name = "1920 x 1080 at 125 % (1536 x 864)", .width = 1536, .height = 864},
            {.name = "1920 x 1080 at 150 % (1280 x 720)", .width = 1280, .height = 720},
            {.name = "1920 x 1080 at 100 %", .width = 1920, .height = 1080},
            {.name = "2560 x 1440 at 100 %", .width = 2560, .height = 1440},
        };
        constexpr int chrome = 100;
        std::cout << "\n### Table 5: the largest scale at which each candidate fits a display (with the keyboard; "
                  << chrome << " px of height for the bars), and the largest of the size menu's steps\n\n"
                  << "| Display |";
        for (const auto c : lc::candidates)
        {
            std::cout << " " << lc::nameOf(c) << " |";
        }
        std::cout << "\n|---|---|---|---|\n";
        for (const auto& d : displays)
        {
            std::cout << "| " << d.name << " |";
            for (const auto c : lc::candidates)
            {
                const auto a = lc::arrange(c);
                const float most = std::min(static_cast<float>(d.width) / static_cast<float>(a.size.x),
                                            static_cast<float>(d.height - chrome) / static_cast<float>(a.size.y));
                float step = 0.0f;
                for (const float s : {0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f})
                {
                    if (s <= most + 1e-6f)
                    {
                        step = s;
                    }
                }
                std::cout << " " << fixed(most * 100.0, 0) << " % ("
                          << (step > 0.0f ? fixed(step * 100.0, 0) + " %" : std::string("none")) << ") |";
            }
            std::cout << "\n";
        }

        std::cout << "\n### Table 6: a cutoff knob's Hz as v3.040's option would show it\n\n"
                  << "| Knob | Its own term (F27) | With the Filter Control at 5 | With the Filter Control at 0 "
                     "|\n|---|---|---|---|\n";
        const auto valueFont = theme.valueFont();
        float widest = 0.0f;
        for (const float k : {0.0f, 2.5f, 5.0f, 7.5f, 10.0f})
        {
            const auto own = lc::hzText(lc::ownTermHz(k));
            const auto with5 = lc::hzText(lc::staticCutoffHz(k, 5.0f, 48000.0));
            const auto with0 = lc::hzText(lc::staticCutoffHz(k, 0.0f, 48000.0));
            for (const auto& s : {own, with5, with0})
            {
                widest = std::max(widest, juce::GlyphArrangement::getStringWidth(valueFont, s));
            }
            std::cout << "| " << fixed(k, 1) << " | " << own << " | " << with5 << " | " << with0 << " |\n";
        }
        std::cout << "\nThe widest of these texts is " << fixed(widest, 0) << " px in the value font (a knob gives "
                  << 46 << ").\n";

        // The views the owner compares.
        struct Shot
        {
            lc::Candidate candidate;
            lc::View view;
            const char* name;
        };
        const lc::View home{};
        const std::vector<Shot> shots{
            {.candidate = lc::Candidate::partView, .view = home, .name = "A-home"},
            {
                .candidate = lc::Candidate::partView,
                .view = {.part = 1, .page = 6, .stepPage = 0},
                .name = "A-part-B-delay",
            },
            {.candidate = lc::Candidate::bothParts, .view = home, .name = "B-home"},
            {
                .candidate = lc::Candidate::bothParts,
                .view = {.part = 0, .page = 1, .stepPage = 1},
                .name = "B-arp-steps-9-16",
            },
            {.candidate = lc::Candidate::pages, .view = home, .name = "C-voice"},
            {.candidate = lc::Candidate::pages, .view = {.part = 0, .page = 1, .stepPage = 0}, .name = "C-modulation"},
            {.candidate = lc::Candidate::pages, .view = {.part = 0, .page = 2, .stepPage = 0}, .name = "C-effects"},
            {.candidate = lc::Candidate::pages, .view = {.part = 0, .page = 3, .stepPage = 0}, .name = "C-arpeggiator"},
        };
        for (const auto& s : shots)
        {
            processor.selectPart(static_cast<std::size_t>(s.view.part));
            lc::CandidateView view(processor, lc::arrange(s.candidate));
            view.setView(s.view);
            for (auto* control : view.placedControls())
            {
                (void)control->update();
            }
            writeImage(view, out, s.name);
        }
        processor.selectPart(0);
    }
    (void)root.deleteRecursively();
}

TEST_CASE("The synth's layout as built report", "[.][layout-built-report]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto root = juce::File::createTempFile("brutalis-layout-built");
    REQUIRE(root.createDirectory());
    const auto outDir = juce::SystemStats::getEnvironmentVariable("ANOESIS_LAYOUT_OUT", {});
    const juce::File out = outDir.isEmpty() ? juce::File() : juce::File(outDir);
    if (out != juce::File())
    {
        (void)out.createDirectory();
    }
    {
        brutalis::SettingsStore store(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        brutalis::PluginProcessor processor({.seed = 3, .store = &store, .settings = settings});
        processor.setRateAndBufferSizeDetails(48000.0, 256);
        processor.prepareToPlay(48000.0, 256);
        brutalis::PluginEditor editor(processor);
        (void)editor.tick();

        struct Shot
        {
            std::string name;
            std::size_t part = 0;
            std::size_t page = 0;
            std::size_t stepPage = 0;
            bool keys = true;
        };
        std::vector<Shot> shots;
        shots.push_back({.name = "built-home"});
        shots.push_back({.name = "built-part-b", .part = 1});
        shots.push_back({.name = "built-delay", .page = 6});
        shots.push_back({.name = "built-steps-9-16", .stepPage = 1});
        shots.push_back({.name = "built-no-keys", .keys = false});

        std::cout << "\n### The editor as built: each view (drawn in software at 100 %; ms, median of 21)\n\n"
                  << "| View | Size | Components shown | Drawn |\n|---|---|---|---|\n";
        for (const auto& shot : shots)
        {
            processor.selectPart(shot.part);
            processor.showDeckPage(shot.page);
            processor.showStepPage(shot.stepPage);
            processor.showKeyboard(shot.keys);
            (void)editor.tick();
            int shown = 0;
            for (const auto* c : editor.design().getChildren())
            {
                shown += c->isVisible() ? 1 : 0;
            }
            std::cout << "| " << shot.name << " | " << editor.getWidth() << " x " << editor.getHeight() << " | "
                      << shown << " | " << fixed(drawMillis(editor), 1) << " |\n";
            if (out != juce::File())
            {
                const auto image = headless::render(editor, 2.0f);
                const auto file = out.getChildFile(juce::String(shot.name) + ".png");
                (void)file.deleteFile();
                juce::FileOutputStream stream(file);
                juce::PNGImageFormat png;
                (void)png.writeImageToStream(image, stream);
            }
        }
    }
    (void)root.deleteRecursively();
}
