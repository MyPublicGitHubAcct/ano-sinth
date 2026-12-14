// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

// M1.11 task 2, stage 1 (docs/gui/design.md): the visual design's candidates
// on a toy model of their own. Three original directions as themes (every
// colour, metric and typeface in one place), the interaction as settings
// apart from any component, the components drawn as vectors from a theme,
// and their accessibility handlers. Nothing here knows Brutalis.

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace anoesis::test::gui_design
{

// ---------------------------------------------------------------------------
// The toy model

/// What a control did to the model, in order.
struct Call
{
    enum class Kind : std::uint8_t
    {
        begin,
        set,
        end,
    };
    Kind kind = Kind::begin;
    std::size_t index = 0;
    float value = 0.0f;
};

/// One toy control: a name, a default, steps (0 continuous), and how its
/// value reads.
struct ToyControl
{
    juce::String name;
    float defaultValue = 0.0f;
    int steps = 0;
    /// Its entries, for a stepped control shown by name; else a number.
    juce::StringArray entries;
    juce::String unit;
    float low = 0.0f;
    float high = 10.0f;
};

/// A control table with names and a parse (the two calls the design adds to
/// task 1's model for accessibility), values set by "a host" at any moment,
/// and a log of the gestures.
class DesignRows final : public gui::ControlTable
{
public:
    explicit DesignRows(std::vector<ToyControl> controls);

    [[nodiscard]] std::size_t size() const noexcept override;
    [[nodiscard]] float value(std::size_t i) const noexcept override;
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override;
    [[nodiscard]] int steps(std::size_t i) const noexcept override;
    [[nodiscard]] juce::String text(std::size_t i, float v) const override;
    void begin(std::size_t i) override;
    void set(std::size_t i, float v) override;
    void end(std::size_t i) override;

    /// The control's name, for its caption and a screen reader.
    [[nodiscard]] juce::String name(std::size_t i) const override;
    /// The value a typed text means, if it means one.
    [[nodiscard]] std::optional<float> parse(std::size_t i, const juce::String& text) const override;

    void setFromHost(std::size_t i, float v);
    std::vector<Call> log;

private:
    std::vector<ToyControl> rows;
    std::vector<float> values;
};

/// The toy synth's controls: an oscillator, a filter, an envelope, the LCD's
/// effect and the meter's neighbours. Index constants below.
std::vector<ToyControl> toyControls();

namespace row
{
inline constexpr std::size_t wave = 0;
inline constexpr std::size_t octave = 1;
inline constexpr std::size_t note = 2;
inline constexpr std::size_t voices = 3;
inline constexpr std::size_t fine = 4;
inline constexpr std::size_t volume = 5;
inline constexpr std::size_t phase = 6;
inline constexpr std::size_t detune = 7;
inline constexpr std::size_t stereo = 8;
inline constexpr std::size_t pan = 9;
inline constexpr std::size_t retrig = 10;
inline constexpr std::size_t invert = 11;
inline constexpr std::size_t filterType = 12;
inline constexpr std::size_t slope = 13;
inline constexpr std::size_t cutoff = 14;
inline constexpr std::size_t resonance = 15;
inline constexpr std::size_t drive = 16;
inline constexpr std::size_t attack = 17;
inline constexpr std::size_t decay = 18;
inline constexpr std::size_t sustain = 19;
inline constexpr std::size_t release = 20;
inline constexpr std::size_t keytrack = 21;
inline constexpr std::size_t count = 22;
} // namespace row

// ---------------------------------------------------------------------------
// The theme: every colour, metric and typeface in one place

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
    juce::Colour keyDown;
    juce::Colour wheel;
    juce::Colour wheelRidge;
};

enum class KnobShape : std::uint8_t
{
    slab, ///< a square block with a bar pointer and a straight gauge (Concrete)
    cap,  ///< a round cap on a ring with a lit arc (Instrument)
    line, ///< an outlined circle, a needle and a thin arc (Drafting)
};

enum class SwitchShape : std::uint8_t
{
    block, ///< a filled block with ON/OFF text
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

/// The typefaces a direction uses; null means the system's.
struct Typefaces
{
    juce::Typeface::Ptr caption;
    juce::Typeface::Ptr strong;
    juce::Typeface::Ptr mono;
};

/// The candidate fonts (OFL 1.1), loaded from a folder at run time for the
/// report's images; none in the repo before the decision. Missing files
/// leave the system's.
struct FontSet
{
    Typefaces concrete;   ///< Space Mono
    Typefaces instrument; ///< Barlow Semi Condensed, Share Tech Mono
    Typefaces drafting;   ///< IBM Plex Sans Condensed, IBM Plex Mono
    bool loaded = false;

    static FontSet load(const juce::File& folder);
};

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
    [[nodiscard]] juce::String caption(const juce::String& s) const;
};

/// A: raw and flat. Concrete greys, black rules, square knobs, one signal
/// orange, monospaced capitals.
Theme concrete(const Typefaces& t);
/// B: a dark instrument. Graphite panels, round caps with lit arcs, a warm
/// green-on-black LCD, condensed type.
Theme instrument(const Typefaces& t);
/// C: a light drawing. Paper panels, ink outlines, a needle, one blue.
Theme drafting(const Typefaces& t);
std::vector<Theme> directions(const FontSet& fonts);

// ---------------------------------------------------------------------------
// Contrast (WCAG 2.2)

/// The relative luminance of an opaque colour (WCAG 2.2, sRGB).
double luminance(juce::Colour c);
/// The contrast ratio of two colours, 1 to 21.
double contrast(juce::Colour a, juce::Colour b);

struct ContrastPair
{
    const char* what;
    juce::Colour fore;
    juce::Colour back;
    double minimum; ///< 4.5 for text, 3 for large text and non-text (1.4.11)
};
/// Every pair a direction puts text or a control's state on.
std::vector<ContrastPair> contrastPairs(const Theme& t);

// ---------------------------------------------------------------------------
// The interaction, as settings

enum class GestureOpen : std::uint8_t
{
    onPress,     ///< as task 1's knob and juce::Slider
    onFirstMove, ///< on the first move that changes the value
};

enum class ResetClick : std::uint8_t
{
    none,
    command, ///< Cmd-click on macOS, Ctrl-click elsewhere (JUCE's command key)
    ctrl,    ///< Ctrl-click everywhere: on macOS JUCE reads it as a menu click
    alt,     ///< juce::Slider's default single-click reset
};

enum class SteppedDrag : std::uint8_t
{
    snap,          ///< the continuous drag, rounded to the nearest step
    pixelsPerStep, ///< a fixed distance per step, whatever the count
};

struct Interaction
{
    float dragPixels = 250.0f; ///< for the whole range
    float fineRatio = 0.1f;    ///< Shift
    bool fineReanchors = true; ///< Shift mid-drag continues from where it is
    bool altRotary = true;
    GestureOpen open = GestureOpen::onFirstMove;
    ResetClick reset = ResetClick::command;
    SteppedDrag stepped = SteppedDrag::pixelsPerStep;
    float pixelsPerStep = 16.0f;
    float wheelNotch = 0.02f;   ///< a wheel's notch, whatever the platform's delta
    float smoothWheel = 0.5f;   ///< a trackpad's delta's share of the range
    float keyStep = 0.01f;      ///< an arrow key
    float keyFineStep = 0.001f; ///< Shift and an arrow key
};

/// The answers a candidate interaction gives the platform's events, apart
/// from any drawing: one control of a table, its gestures and values.
class Gesturer
{
public:
    Gesturer(gui::ControlTable& table, std::size_t index, const Interaction& settings);

    void press(juce::Point<float> at, juce::ModifierKeys mods, juce::Point<float> centre);
    void drag(juce::Point<float> at, juce::ModifierKeys mods);
    void release();
    void doubleClick();
    void wheel(const juce::MouseWheelDetails& w);
    bool key(const juce::KeyPress& k);
    /// The accessibility value interface's set, in a gesture of its own.
    void setInOneGesture(float v);

    /// The last press was a menu click (right-click; Ctrl-click on macOS).
    [[nodiscard]] bool menuRequested() const noexcept
    {
        return menu;
    }
    /// The last press and release changed nothing: the value is to be shown.
    [[nodiscard]] bool clickedToShow() const noexcept
    {
        return shown;
    }
    [[nodiscard]] bool isDragging() const noexcept
    {
        return pressed;
    }

private:
    void send(float v);
    [[nodiscard]] float stepSize() const;

    gui::ControlTable* table;
    std::size_t control;
    Interaction s;
    bool pressed = false;
    bool open = false;
    bool moved = false;
    bool rotary = false;
    bool fine = false;
    bool menu = false;
    bool shown = false;
    float anchorValue = 0.0f;
    float anchorY = 0.0f;
    float lastSent = 0.0f;
    juce::Point<float> dial;
    float wheelCarry = 0.0f;
};

// ---------------------------------------------------------------------------
// The components, drawn from a theme

/// What every control shares: the table, the index, the theme, the gesture
/// logic, its focus ring, and the accessibility handler over the table.
class ThemedControl : public gui::LiveComponent
{
public:
    enum class Role : std::uint8_t
    {
        knob,
        fader,
        stepper,
        toggle,
        menu,
    };

    ThemedControl(DesignRows& rows, std::size_t index, const Theme& theme, const Interaction& settings, Role role);

    bool update() override;
    [[nodiscard]] float shown() const noexcept
    {
        return shownValue;
    }
    [[nodiscard]] Gesturer& gestures() noexcept
    {
        return gesturer;
    }
    [[nodiscard]] DesignRows& model() const noexcept
    {
        return *rows;
    }
    [[nodiscard]] std::size_t index() const noexcept
    {
        return control;
    }
    [[nodiscard]] const Theme& theme() const noexcept
    {
        return *look;
    }
    [[nodiscard]] Role role() const noexcept
    {
        return kind;
    }
    /// Drawn as focused (the keyboard focus ring), whatever the window says.
    void showFocus(bool on);

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    bool keyPressed(const juce::KeyPress& k) override;
    void focusGained(FocusChangeType cause) override;
    void focusLost(FocusChangeType cause) override;

    /// The handler a screen reader reads. JUCE's getAccessibilityHandler()
    /// returns none for a component with no window, so a headless test calls
    /// this directly.
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

protected:
    [[nodiscard]] bool focused() const noexcept
    {
        return focusShown;
    }
    void paintFocus(juce::Graphics& g, juce::Rectangle<float> around) const;
    /// The point a rotary (Alt) drag turns around.
    [[nodiscard]] virtual juce::Point<float> centre() const;

    float shownValue = 0.0f;

private:
    DesignRows* rows;
    std::size_t control;
    const Theme* look;
    Role kind;
    Gesturer gesturer;
    bool focusShown = false;
};

class ThemedKnob final : public ThemedControl
{
public:
    ThemedKnob(DesignRows& rows, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;

protected:
    [[nodiscard]] juce::Point<float> centre() const override;

private:
    [[nodiscard]] juce::Rectangle<float> dialArea() const;
};

class ThemedFader final : public ThemedControl
{
public:
    ThemedFader(DesignRows& rows, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;
};

/// A value in a box, stepped by dragging or by its arrows.
class ThemedStepper final : public ThemedControl
{
public:
    ThemedStepper(DesignRows& rows, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;
};

class ThemedToggle final : public ThemedControl
{
public:
    ThemedToggle(DesignRows& rows, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;
    void mouseUp(const juce::MouseEvent& e) override;
};

/// A menu button: the current entry and a ▼; a click opens the popup.
class ThemedMenuButton final : public ThemedControl
{
public:
    ThemedMenuButton(DesignRows& rows, std::size_t index, const Theme& theme, const Interaction& settings);
    void paint(juce::Graphics& g) override;
};

/// A popup with headed columns, drawn as the menu's look (a real popup is a
/// window of its own; its items draw with the same theme).
class PopupSheet final : public juce::Component
{
public:
    struct Column
    {
        juce::String heading;
        juce::StringArray entries;
    };
    PopupSheet(const Theme& theme, std::vector<Column> columns, juce::String ticked);
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    std::vector<Column> cols;
    juce::String tick;
};

/// The LCD: a title line, a page of name and value lines, one selected (the
/// clicked control's value shown there), a checkbox for the page's effect.
class ThemedLcd final : public juce::Component
{
public:
    struct Line
    {
        juce::String name;
        juce::String value;
    };
    ThemedLcd(const Theme& theme, juce::String title, std::vector<Line> lines, int selected, bool enabled);
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    juce::String heading;
    std::vector<Line> page;
    int chosen;
    bool on;
};

/// Two levels (0–1 linear) and their over lamps.
class ThemedMeter final : public juce::Component
{
public:
    ThemedMeter(const Theme& theme, float left, float right, bool overLeft, bool overRight);
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    float l;
    float r;
    bool ol;
    bool orr;
};

/// Keys from a C, some held.
class ThemedKeyboard final : public juce::Component
{
public:
    ThemedKeyboard(const Theme& theme, int octaves, std::vector<int> held);
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    int span;
    std::vector<int> down;
};

/// A pitch or mod wheel, at a position 0–1 (the bend's centre 0.5).
class ThemedWheel final : public juce::Component
{
public:
    ThemedWheel(const Theme& theme, juce::String caption, float position, bool centred);
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    juce::String name;
    float pos;
    bool centre;
};

/// A titled panel frame.
class ThemedPanel final : public juce::Component
{
public:
    ThemedPanel(const Theme& theme, juce::String title);
    void paint(juce::Graphics& g) override;
    [[nodiscard]] juce::Rectangle<int> content() const;

private:
    const Theme* look;
    juce::String heading;
};

// ---------------------------------------------------------------------------
// The sheets the owner compares

/// Every component in a direction, in its states: a knob at 0, ½, 1 and
/// focused; a fader; steppers; toggles off and on; a menu button and its
/// popup; the LCD; the meter; the keyboard and wheels.
class ComponentSheet final : public juce::Component
{
public:
    ComponentSheet(DesignRows& rows, const Theme& theme, const Interaction& settings);
    ~ComponentSheet() override;
    ComponentSheet(const ComponentSheet&) = delete;
    ComponentSheet& operator=(const ComponentSheet&) = delete;
    ComponentSheet(ComponentSheet&&) = delete;
    ComponentSheet& operator=(ComponentSheet&&) = delete;
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    std::vector<std::unique_ptr<juce::Component>> parts;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> notes;
};

/// One whole panel: an oscillator, a filter, an amp envelope, the LCD with
/// an effect page, the meter, the keyboard and wheels.
class WholePanel final : public juce::Component
{
public:
    WholePanel(DesignRows& rows, const Theme& theme, const Interaction& settings);
    ~WholePanel() override;
    WholePanel(const WholePanel&) = delete;
    WholePanel& operator=(const WholePanel&) = delete;
    WholePanel(WholePanel&&) = delete;
    WholePanel& operator=(WholePanel&&) = delete;
    void paint(juce::Graphics& g) override;

    /// Every live control on it.
    [[nodiscard]] std::vector<ThemedControl*> controls() const;

private:
    const Theme* look;
    std::vector<std::unique_ptr<juce::Component>> parts;
};

} // namespace anoesis::test::gui_design
