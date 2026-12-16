// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 2 (docs/gui/design.md#as-built): a theme's contrast, its fonts
// and captions, and JUCE's own widgets in its colours.

#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace
{

namespace gui = anoesis::gui;
namespace toy = anoesis::test::gui_toy;
using Catch::Matchers::WithinAbs;

} // namespace

TEST_CASE("Contrast is WCAG 2.2's ratio", "[gui][theme]")
{
    CHECK_THAT(gui::contrast(juce::Colours::white, juce::Colours::black), WithinAbs(21.0, 1.0e-9));
    CHECK_THAT(gui::contrast(juce::Colours::black, juce::Colours::white), WithinAbs(21.0, 1.0e-9));
    CHECK_THAT(gui::contrast(juce::Colours::white, juce::Colours::white), WithinAbs(1.0, 1.0e-9));
    // #767676 on white is the usual 4.54:1; #777777 the first grey below 4.5.
    CHECK_THAT(gui::contrast(juce::Colour(0xff767676), juce::Colours::white), WithinAbs(4.54, 0.005));
    CHECK(gui::contrast(juce::Colour(0xff777777), juce::Colours::white) < 4.5);
    // The linear part of sRGB's curve: 10/255 is below 0.04045.
    CHECK_THAT(gui::luminance(juce::Colour(0xff0a0a0a)), WithinAbs((10.0 / 255.0) / 12.92, 1.0e-12));
    CHECK_THAT(gui::luminance(juce::Colour(0xffff0000)), WithinAbs(0.2126, 1.0e-12));
    CHECK_THAT(gui::luminance(juce::Colour(0xff00ff00)), WithinAbs(0.7152, 1.0e-12));
    CHECK_THAT(gui::luminance(juce::Colour(0xff0000ff)), WithinAbs(0.0722, 1.0e-12));
}

TEST_CASE("A theme's failures are the pairs below their minimum", "[gui][theme]")
{
    auto theme = toy::toyTheme();
    CHECK(gui::contrastPairs(theme).size() == 14);
    CHECK(gui::contrastFailures(theme).empty());

    // A caption too light for the panel, and a held key too near white.
    theme.colour.label = juce::Colour(0xffa0a0a0);
    theme.colour.keyDown = juce::Colour(0xffd0d8f0);
    const auto failed = gui::contrastFailures(theme);
    REQUIRE(failed.size() == 3); // caption on panel, on background, held white key
    CHECK(juce::String(failed[0].what) == "caption on panel");
    CHECK(juce::String(failed[1].what) == "caption on background");
    CHECK(juce::String(failed[2].what) == "held white key");
}

TEST_CASE("A theme's fonts are its typefaces at its sizes, or the system's", "[gui][theme]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    auto theme = toy::toyTheme();
    CHECK_THAT(theme.captionFont().getHeight(), WithinAbs(11.5f, 1.0e-4f));
    CHECK_THAT(theme.valueFont().getHeight(), WithinAbs(11.0f, 1.0e-4f));
    CHECK_THAT(theme.headingFont().getHeight(), WithinAbs(13.0f, 1.0e-4f));
    CHECK_THAT(theme.lcdFont().getHeight(), WithinAbs(13.0f, 1.0e-4f));

    const auto mono =
        juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.0f, 0)).getTypefacePtr();
    REQUIRE(mono != nullptr);
    theme.type.mono = mono;
    CHECK(theme.valueFont().getTypefacePtr() == mono);
    CHECK(theme.lcdFont().getTypefacePtr() == mono);
    CHECK(theme.captionFont().getTypefacePtr() != mono);

    CHECK(theme.caption("Cutoff") == "Cutoff");
    theme.size.upperCase = true;
    CHECK(theme.caption("Cutoff") == "CUTOFF");
}

TEST_CASE("JUCE's menus and buttons take the theme's colours and fonts", "[gui][theme]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = toy::toyTheme();
    gui::ThemeLook look(theme);
    CHECK(look.findColour(juce::PopupMenu::backgroundColourId) == theme.colour.knobBody);
    CHECK(look.findColour(juce::PopupMenu::textColourId) == theme.colour.value);
    CHECK(look.findColour(juce::PopupMenu::highlightedBackgroundColourId) == theme.colour.accent);
    CHECK(look.findColour(juce::PopupMenu::highlightedTextColourId) == theme.colour.onAccent);
    CHECK(look.findColour(juce::PopupMenu::headerTextColourId) == theme.colour.heading);
    CHECK(look.findColour(juce::TextButton::buttonOnColourId) == theme.colour.accent);
    CHECK_THAT(look.getPopupMenuFont().getHeight(), WithinAbs(13.0f, 1.0e-4f));

    // A tooltip is the LCD's: its face reaches the corners, as its window is
    // opaque.
    CHECK(look.findColour(juce::TooltipWindow::textColourId) == theme.colour.lcdText);
    {
        const juce::Image tip(juce::Image::ARGB, 120, 24, true, juce::SoftwareImageType());
        {
            juce::Graphics g(tip);
            look.drawTooltip(g, "A tip", 120, 24);
        }
        CHECK(tip.getPixelAt(0, 0) == theme.colour.lcdBack);
        CHECK(tip.getPixelAt(110, 12) == theme.colour.lcdBack);
    }

    // A dark theme's menu is a shade above its panel, not its knobs' face.
    auto dark = theme;
    dark.colour.panel = juce::Colour(0xff1f2226);
    dark.colour.knobBody = juce::Colour(0xff000000);
    const gui::ThemeLook darkLook(dark);
    CHECK(darkLook.findColour(juce::PopupMenu::backgroundColourId) == dark.colour.panel.brighter(0.1f));

    // The section heading is drawn in the heading's colour with the accent's
    // rule beneath.
    const juce::Image image(juce::Image::ARGB, 160, 24, true, juce::SoftwareImageType());
    {
        juce::Graphics g(image);
        g.fillAll(theme.colour.knobBody);
        look.drawPopupMenuSectionHeader(g, {0, 0, 160, 24}, "Oscillators");
    }
    CHECK(image.getPixelAt(80, 22) == theme.colour.accent);
}
