// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <vector>

namespace anoesis::gui
{

/// A design's colours by role (docs/gui/design.md#as-built). Every component
/// reads its colours here; none holds one of its own.
struct Palette
{
    juce::Colour background; ///< behind the panels
    juce::Colour panel;      ///< a panel's face
    juce::Colour panelEdge;  ///< its border and rules
    juce::Colour heading;    ///< a panel's title
    juce::Colour label;      ///< a control's caption
    juce::Colour value;      ///< a control's value text
    juce::Colour accent;     ///< the value arc, a lit switch
    juce::Colour onAccent;   ///< text on the accent
    juce::Colour track;      ///< the unlit part of an arc or fader
    juce::Colour knobBody;
    juce::Colour knobEdge;
    juce::Colour pointer;
    juce::Colour focus; ///< the keyboard focus ring
    juce::Colour lcdBack;
    juce::Colour lcdText;
    juce::Colour lcdDim;
    juce::Colour lcdSelect;     ///< the selected line's band
    juce::Colour lcdSelectText; ///< text on it
    juce::Colour meterLow;
    juce::Colour meterHigh;
    juce::Colour meterOver;
    juce::Colour keyWhite;
    juce::Colour keyBlack;
    juce::Colour keyDown; ///< a held key, white or black
    juce::Colour wheel;
    juce::Colour wheelRidge;
};

/// How a knob, a fader's thumb, a stepper's box and a panel's title are drawn.
enum class KnobShape : std::uint8_t
{
    slab, ///< a square block with a bar pointer, a title bar
    cap,  ///< a round cap on a ring with a lit arc
    line, ///< an outlined circle, a needle and a thin arc, a ruled title
};

/// How a switch is drawn.
enum class SwitchShape : std::uint8_t
{
    block, ///< a filled block with ON or OFF
    led,   ///< a lamp beside its caption
    box,   ///< an outlined box, ticked
};

struct Metrics
{
    float corner = 0.0f;   ///< panels' and boxes' corner radius
    float rule = 1.0f;     ///< border and rule width
    float arcWidth = 3.0f; ///< a knob's arc or gauge
    float caption = 11.0f; ///< caption text height
    float valueText = 11.0f;
    float heading = 12.0f;
    float lcdText = 13.0f;
    bool upperCase = false; ///< captions and headings in capitals
    bool segmentedMeter = false;
};

/// The typefaces a design uses; a null one is the system's.
struct Typefaces
{
    juce::Typeface::Ptr caption; ///< captions
    juce::Typeface::Ptr strong;  ///< headings
    juce::Typeface::Ptr mono;    ///< values and the LCD
};

/// A design as data: its colours, metrics, shapes and typefaces. A skin is
/// another Theme; a component holds a reference to one, which must outlive it.
struct Theme
{
    juce::String name;
    Palette colour;
    Metrics size;
    KnobShape knob = KnobShape::cap;
    SwitchShape toggle = SwitchShape::led;
    Typefaces type;

    [[nodiscard]] juce::Font captionFont() const;
    [[nodiscard]] juce::Font valueFont() const;
    [[nodiscard]] juce::Font headingFont() const;
    [[nodiscard]] juce::Font lcdFont() const;
    /// A caption or heading as the design sets it (in capitals, or as given).
    [[nodiscard]] juce::String caption(const juce::String& s) const;
};

/// The relative luminance of an opaque colour (WCAG 2.2, sRGB), 0 to 1.
[[nodiscard]] double luminance(juce::Colour c);
/// The contrast ratio of two colours (WCAG 2.2), 1 to 21.
[[nodiscard]] double contrast(juce::Colour a, juce::Colour b);

/// A colour a design puts on another, and the ratio it must reach.
struct ContrastPair
{
    const char* what;
    juce::Colour fore;
    juce::Colour back;
    double minimum; ///< 4.5 for text, 3 for a control's state (WCAG 1.4.11)
};

/// Every pair a theme puts text or a control's state on.
[[nodiscard]] std::vector<ContrastPair> contrastPairs(const Theme& t);
/// The pairs below their minimum: none for a theme that meets WCAG 2.2 AA.
[[nodiscard]] std::vector<ContrastPair> contrastFailures(const Theme& t);

} // namespace anoesis::gui
