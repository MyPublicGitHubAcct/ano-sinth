// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace anoesis::gui
{

namespace
{

juce::Font fontFrom(const juce::Typeface::Ptr& face, float height)
{
    if (face != nullptr)
    {
        return {juce::FontOptions(face).withHeight(height)};
    }
    return {juce::FontOptions(height)};
}

} // namespace

juce::Font Theme::captionFont() const
{
    return fontFrom(type.caption, size.caption);
}

juce::Font Theme::valueFont() const
{
    return fontFrom(type.mono, size.valueText);
}

juce::Font Theme::headingFont() const
{
    return fontFrom(type.strong, size.heading);
}

juce::Font Theme::lcdFont() const
{
    return fontFrom(type.mono, size.lcdText);
}

juce::String Theme::caption(const juce::String& s) const
{
    return size.upperCase ? s.toUpperCase() : s;
}

double luminance(juce::Colour c)
{
    const auto channel = [](std::uint8_t v)
    {
        const double s = static_cast<double>(v) / 255.0;
        return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    return (0.2126 * channel(c.getRed())) + (0.7152 * channel(c.getGreen())) + (0.0722 * channel(c.getBlue()));
}

double contrast(juce::Colour a, juce::Colour b)
{
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

std::vector<ContrastPair> contrastPairs(const Theme& t)
{
    const auto& c = t.colour;
    const auto pair = [](const char* what, juce::Colour fore, juce::Colour back, double minimum)
    {
        return ContrastPair{.what = what, .fore = fore, .back = back, .minimum = minimum};
    };
    return {
        pair("heading on panel", c.heading, c.panel, 4.5),
        pair("caption on panel", c.label, c.panel, 4.5),
        pair("value on panel", c.value, c.panel, 4.5),
        pair("caption on background", c.label, c.background, 4.5),
        pair("text on accent", c.onAccent, c.accent, 4.5),
        pair("LCD text", c.lcdText, c.lcdBack, 4.5),
        pair("LCD dim text", c.lcdDim, c.lcdBack, 4.5),
        pair("LCD selected text", c.lcdSelectText, c.lcdSelect, 4.5),
        pair("value arc on its track", c.accent, c.track, 3.0),
        pair("accent on panel", c.accent, c.panel, 3.0),
        pair("pointer on knob", c.pointer, c.knobBody, 3.0),
        pair("focus ring on panel", c.focus, c.panel, 3.0),
        pair("held white key", c.keyDown, c.keyWhite, 3.0),
        pair("held black key", c.keyDown, c.keyBlack, 3.0),
    };
}

std::vector<ContrastPair> contrastFailures(const Theme& t)
{
    auto all = contrastPairs(t);
    std::erase_if(all, [](const ContrastPair& p) { return contrast(p.fore, p.back) >= p.minimum; });
    return all;
}

} // namespace anoesis::gui
