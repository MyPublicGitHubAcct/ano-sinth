// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "brutalis_theme.hpp"

#include <brutalis_fonts.h>

#include <cstddef>
#include <cstdint>

namespace brutalis
{

namespace
{

juce::Colour hex(std::uint32_t rgb)
{
    return juce::Colour(0xff000000U | rgb);
}

juce::Typeface::Ptr face(const char* data, int size)
{
    return juce::Typeface::createSystemTypefaceFor(data, static_cast<std::size_t>(size));
}

} // namespace

anoesis::gui::Theme brutalisTheme()
{
    namespace gui = anoesis::gui;
    namespace fonts = brutalis_fonts;
    return {
        .name = "Drafting",
        .colour =
            {
                .background = hex(0xdcddd8),
                .panel = hex(0xf5f3ed),
                .panelEdge = hex(0x1b1f23),
                .heading = hex(0x1b1f23),
                .label = hex(0x4b5158),
                .value = hex(0x1b1f23),
                .accent = hex(0x1f5bc4),
                .onAccent = hex(0xffffff),
                .track = hex(0xc5c9cd),
                .knobBody = hex(0xffffff),
                .knobEdge = hex(0x1b1f23),
                .pointer = hex(0x1b1f23),
                .focus = hex(0xd2421a),
                .lcdBack = hex(0xffffff),
                .lcdText = hex(0x1b1f23),
                .lcdDim = hex(0x5a6168),
                .lcdSelect = hex(0x1f5bc4),
                .lcdSelectText = hex(0xffffff),
                .meterLow = hex(0x1b1f23),
                .meterHigh = hex(0x1f5bc4),
                .meterOver = hex(0xd2421a),
                .keyWhite = hex(0xffffff),
                .keyBlack = hex(0x1b1f23),
                .keyDown = hex(0x2f6fd8),
                .wheel = hex(0xffffff),
                .wheelRidge = hex(0xc5c9cd),
            },
        .size =
            {
                .corner = 2.0f,
                .rule = 1.25f,
                .arcWidth = 2.0f,
                .caption = 11.5f,
                .valueText = 11.0f,
                .heading = 13.0f,
                .lcdText = 13.0f,
                .upperCase = false,
                .segmentedMeter = false,
            },
        .knob = gui::KnobShape::line,
        .toggle = gui::SwitchShape::box,
        .type =
            {
                .caption = face(fonts::IBMPlexSansCondensedMedium_ttf, fonts::IBMPlexSansCondensedMedium_ttfSize),
                .strong = face(fonts::IBMPlexSansCondensedSemiBold_ttf, fonts::IBMPlexSansCondensedSemiBold_ttfSize),
                .mono = face(fonts::IBMPlexMonoRegular_ttf, fonts::IBMPlexMonoRegular_ttfSize),
            },
    };
}

} // namespace brutalis
