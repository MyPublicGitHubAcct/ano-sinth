// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "design_candidates.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <utility>

namespace anoesis::test::gui_design
{

namespace
{

constexpr float pi = std::numbers::pi_v<float>;
/// A knob's sweep: 0 at 7:30, 1 at 4:30, measured from 12 o'clock.
constexpr float sweepStart = -0.75f * pi;
constexpr float sweepEnd = 0.75f * pi;

float snappedTo(float v, int steps)
{
    if (steps <= 1)
    {
        return v;
    }
    const auto last = static_cast<float>(steps - 1);
    return std::round(v * last) / last;
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

juce::Colour hex(std::uint32_t rgb)
{
    return juce::Colour(0xff000000U | rgb);
}

juce::Font fontFrom(const juce::Typeface::Ptr& face, float height)
{
    if (face != nullptr)
    {
        return {juce::FontOptions(face).withHeight(height)};
    }
    return {juce::FontOptions(height)};
}

bool isBipolar(const DesignRows& rows, std::size_t i)
{
    return rows.steps(i) == 0 && sameBits(rows.defaultValue(i), 0.5f);
}

} // namespace

// ---------------------------------------------------------------------------
// The toy model

DesignRows::DesignRows(std::vector<ToyControl> controls) : rows(std::move(controls))
{
    values.reserve(rows.size());
    for (const auto& r : rows)
    {
        values.push_back(r.defaultValue);
    }
}

std::size_t DesignRows::size() const noexcept
{
    return rows.size();
}

float DesignRows::value(std::size_t i) const noexcept
{
    return values[i];
}

float DesignRows::defaultValue(std::size_t i) const noexcept
{
    return rows[i].defaultValue;
}

int DesignRows::steps(std::size_t i) const noexcept
{
    return rows[i].steps;
}

juce::String DesignRows::text(std::size_t i, float v) const
{
    const auto& r = rows[i];
    if (!r.entries.isEmpty())
    {
        const int last = r.entries.size() - 1;
        return r.entries[juce::jlimit(0, last, juce::roundToInt(v * static_cast<float>(last)))];
    }
    if (r.unit == "Hz")
    {
        const float hz = r.low * std::pow(r.high / r.low, v);
        if (hz >= 1000.0f)
        {
            return juce::String(hz / 1000.0f, 2) + " kHz";
        }
        return juce::String(juce::roundToInt(hz)) + " Hz";
    }
    if (r.unit == "ms")
    {
        const float ms = r.low * std::pow(r.high / r.low, v);
        if (ms >= 1000.0f)
        {
            return juce::String(ms / 1000.0f, 2) + " s";
        }
        if (ms < 10.0f)
        {
            return juce::String(ms, 2) + " ms";
        }
        // juce::String(x, 0) is every digit, not none.
        return juce::String(juce::roundToInt(ms)) + " ms";
    }
    const float shown = r.low + ((r.high - r.low) * v);
    return juce::String(shown, 2) + r.unit;
}

void DesignRows::begin(std::size_t i)
{
    log.push_back({.kind = Call::Kind::begin, .index = i});
}

void DesignRows::set(std::size_t i, float v)
{
    log.push_back({.kind = Call::Kind::set, .index = i, .value = v});
    values[i] = v;
}

void DesignRows::end(std::size_t i)
{
    log.push_back({.kind = Call::Kind::end, .index = i});
}

juce::String DesignRows::name(std::size_t i) const
{
    return rows[i].name;
}

std::optional<float> DesignRows::parse(std::size_t i, const juce::String& t) const
{
    const auto& r = rows[i];
    const auto typed = t.trim();
    if (!r.entries.isEmpty())
    {
        const int at = r.entries.indexOf(typed, true);
        if (at < 0)
        {
            return std::nullopt;
        }
        return static_cast<float>(at) / static_cast<float>(r.entries.size() - 1);
    }
    if (!typed.containsAnyOf("0123456789"))
    {
        return std::nullopt;
    }
    auto number = static_cast<float>(typed.getDoubleValue());
    const bool kilo = typed.containsIgnoreCase("k");
    const bool seconds = typed.endsWithIgnoreCase("s") && !typed.endsWithIgnoreCase("ms");
    if (kilo || seconds)
    {
        number *= 1000.0f;
    }
    float v = 0.0f;
    if (r.unit == "Hz" || r.unit == "ms")
    {
        v = std::log(std::max(number, r.low) / r.low) / std::log(r.high / r.low);
    }
    else
    {
        v = (number - r.low) / (r.high - r.low);
    }
    return snappedTo(std::clamp(v, 0.0f, 1.0f), r.steps);
}

void DesignRows::setFromHost(std::size_t i, float v)
{
    values[i] = v;
}

std::vector<ToyControl> toyControls()
{
    const auto numeric = [](const char* name, float def, float low, float high, const char* unit)
    {
        return ToyControl{.name = name, .defaultValue = def, .unit = unit, .low = low, .high = high};
    };
    const auto listed = [](const char* name, float def, const juce::StringArray& entries)
    {
        return ToyControl{.name = name, .defaultValue = def, .steps = entries.size(), .entries = entries};
    };
    const juce::StringArray offOn{"Off", "On"};
    std::vector<ToyControl> out;
    out.reserve(row::count);
    out.push_back(
        listed("Wave", 0.0f, {"Saw", "Pulse", "Triangle", "Sine", "Half pulse", "Quarter pulse", "Tri-saw", "Noise"}));
    out.push_back(listed("Octave", 0.5f, {"-4", "-3", "-2", "-1", "0", "+1", "+2", "+3", "+4"}));
    out.push_back(listed("Note", 0.5f,
                         {"-7", "-6", "-5", "-4", "-3", "-2", "-1", "0", "+1", "+2", "+3", "+4", "+5", "+6", "+7"}));
    out.push_back(listed("Voices", 0.125f, {"0", "1", "2", "3", "4", "5", "6", "7", "8"}));
    out.push_back(numeric("Fine", 0.5f, -100.0f, 100.0f, " ct"));
    out.push_back(numeric("Volume", 0.7f, 0.0f, 10.0f, ""));
    out.push_back(numeric("Phase", 0.0f, 0.0f, 360.0f, " deg"));
    out.push_back(numeric("Detune", 0.0f, 0.0f, 10.0f, ""));
    out.push_back(numeric("Stereo", 0.0f, 0.0f, 10.0f, ""));
    out.push_back(numeric("Pan", 0.5f, -100.0f, 100.0f, " %"));
    out.push_back(listed("Retrig", 0.0f, offOn));
    out.push_back(listed("Invert", 0.0f, offOn));
    out.push_back(listed("Filter type", 1.0f / 3.0f, {"Bypass", "Lowpass", "Bandpass", "Highpass"}));
    out.push_back(listed("Slope", 0.0f, {"12 dB", "24 dB"}));
    out.push_back(numeric("Cutoff", 1.0f, 20.0f, 20000.0f, "Hz"));
    out.push_back(numeric("Resonance", 0.0f, 0.0f, 10.0f, ""));
    out.push_back(numeric("Drive", 0.0f, 0.0f, 10.0f, ""));
    out.push_back(numeric("Attack", 0.0f, 1.0f, 10000.0f, "ms"));
    out.push_back(numeric("Decay", 0.5f, 1.0f, 10000.0f, "ms"));
    out.push_back(numeric("Sustain", 1.0f, 0.0f, 10.0f, ""));
    out.push_back(numeric("Release", 0.3f, 1.0f, 10000.0f, "ms"));
    out.push_back(numeric("Keytrack", 0.0f, 0.0f, 100.0f, " %"));
    return out;
}

// ---------------------------------------------------------------------------
// The theme

FontSet FontSet::load(const juce::File& folder)
{
    const auto face = [&](const char* file) -> juce::Typeface::Ptr
    {
        const auto f = folder.getChildFile(file);
        if (!f.existsAsFile())
        {
            return nullptr;
        }
        juce::MemoryBlock data;
        if (!f.loadFileAsData(data))
        {
            return nullptr;
        }
        return juce::Typeface::createSystemTypefaceFor(data.getData(), data.getSize());
    };
    FontSet s;
    s.concrete = {
        .caption = face("spacemono_SpaceMono-Bold.ttf"),
        .strong = face("spacemono_SpaceMono-Bold.ttf"),
        .mono = face("spacemono_SpaceMono-Regular.ttf"),
    };
    s.instrument = {
        .caption = face("barlowsemicondensed_BarlowSemiCondensed-Medium.ttf"),
        .strong = face("barlowsemicondensed_BarlowSemiCondensed-SemiBold.ttf"),
        .mono = face("sharetechmono_ShareTechMono-Regular.ttf"),
    };
    s.drafting = {
        .caption = face("ibmplexsanscondensed_IBMPlexSansCondensed-Medium.ttf"),
        .strong = face("ibmplexsanscondensed_IBMPlexSansCondensed-SemiBold.ttf"),
        .mono = face("ibmplexmono_IBMPlexMono-Regular.ttf"),
    };
    s.loaded = s.concrete.caption != nullptr && s.instrument.caption != nullptr && s.drafting.caption != nullptr;
    return s;
}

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

Theme concrete(const Typefaces& t)
{
    const Palette p{
        .background = hex(0x9a9891),
        .panel = hex(0xcfcdc6),
        .panelEdge = hex(0x111111),
        .heading = hex(0x111111),
        .label = hex(0x1e1e1e),
        .value = hex(0x111111),
        .accent = hex(0xb83a00),
        .onAccent = hex(0xffffff),
        .track = hex(0xedebe4),
        .knobBody = hex(0x232323),
        .knobEdge = hex(0x111111),
        .pointer = hex(0xff6a1a),
        .focus = hex(0x0047ff),
        .lcdBack = hex(0xf3f1ea),
        .lcdText = hex(0x111111),
        .lcdDim = hex(0x555550),
        .lcdSelect = hex(0x111111),
        .lcdSelectText = hex(0xf3f1ea),
        .meterLow = hex(0x111111),
        .meterHigh = hex(0xb83a00),
        .meterOver = hex(0xff3b00),
        .keyWhite = hex(0xf2f1ec),
        .keyBlack = hex(0x151515),
        .keyDown = hex(0xb83a00),
        .wheel = hex(0x2a2a2a),
        .wheelRidge = hex(0x4a4a4a),
    };
    const Metrics m{
        .corner = 0.0f,
        .rule = 2.0f,
        .arcWidth = 5.0f,
        .caption = 10.0f,
        .valueText = 10.0f,
        .heading = 12.0f,
        .lcdText = 12.0f,
        .upperCase = true,
        .segmentedMeter = true,
    };
    return {
        .name = "A. Concrete",
        .colour = p,
        .size = m,
        .knob = KnobShape::slab,
        .toggle = SwitchShape::block,
        .type = t,
    };
}

Theme instrument(const Typefaces& t)
{
    const Palette p{
        .background = hex(0x111315),
        .panel = hex(0x1f2226),
        .panelEdge = hex(0x3a3f45),
        .heading = hex(0xece7dc),
        .label = hex(0xa7acb2),
        .value = hex(0xece7dc),
        .accent = hex(0xe8a93a),
        .onAccent = hex(0x111315),
        .track = hex(0x3b4047),
        .knobBody = hex(0x2c3035),
        .knobEdge = hex(0x4a5058),
        .pointer = hex(0xf4f0e8),
        .focus = hex(0x6cc4f0),
        .lcdBack = hex(0x0a0e09),
        .lcdText = hex(0xa6e57e),
        .lcdDim = hex(0x6e9a58),
        .lcdSelect = hex(0x22361a),
        .lcdSelectText = hex(0xc9f7a8),
        .meterLow = hex(0x6fbf4a),
        .meterHigh = hex(0xe8a93a),
        .meterOver = hex(0xe5483a),
        .keyWhite = hex(0xedeae2),
        .keyBlack = hex(0x17191b),
        .keyDown = hex(0xc2741a),
        .wheel = hex(0x2c3035),
        .wheelRidge = hex(0x454b52),
    };
    const Metrics m{
        .corner = 6.0f,
        .rule = 1.0f,
        .arcWidth = 3.0f,
        .caption = 12.0f,
        .valueText = 12.0f,
        .heading = 14.0f,
        .lcdText = 14.0f,
        .upperCase = false,
        .segmentedMeter = false,
    };
    return {
        .name = "B. Instrument",
        .colour = p,
        .size = m,
        .knob = KnobShape::cap,
        .toggle = SwitchShape::led,
        .type = t,
    };
}

Theme drafting(const Typefaces& t)
{
    const Palette p{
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
    };
    const Metrics m{
        .corner = 2.0f,
        .rule = 1.25f,
        .arcWidth = 2.0f,
        .caption = 11.5f,
        .valueText = 11.0f,
        .heading = 13.0f,
        .lcdText = 13.0f,
        .upperCase = false,
        .segmentedMeter = false,
    };
    return {
        .name = "C. Drafting",
        .colour = p,
        .size = m,
        .knob = KnobShape::line,
        .toggle = SwitchShape::box,
        .type = t,
    };
}

std::vector<Theme> directions(const FontSet& fonts)
{
    return {concrete(fonts.concrete), instrument(fonts.instrument), drafting(fonts.drafting)};
}

// ---------------------------------------------------------------------------
// Contrast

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

// ---------------------------------------------------------------------------
// The interaction

Gesturer::Gesturer(gui::ControlTable& t, std::size_t index, const Interaction& settings)
    : table(&t), control(index), s(settings)
{
}

void Gesturer::press(juce::Point<float> at, juce::ModifierKeys mods, juce::Point<float> centre)
{
    menu = false;
    shown = false;
    moved = false;
    open = false;
    pressed = false;
    if (mods.isPopupMenu())
    {
        menu = true;
        return;
    }
    bool reset = false;
    switch (s.reset)
    {
    case ResetClick::none:
        break;
    case ResetClick::command:
        reset = mods.isCommandDown();
        break;
    case ResetClick::ctrl:
        reset = mods.isCtrlDown();
        break;
    case ResetClick::alt:
        reset = mods.isAltDown();
        break;
    }
    if (reset)
    {
        setInOneGesture(table->defaultValue(control));
        return;
    }
    pressed = true;
    rotary = s.altRotary && mods.isAltDown();
    fine = mods.isShiftDown();
    anchorValue = table->value(control);
    lastSent = anchorValue;
    anchorY = at.y;
    dial = centre;
    if (s.open == GestureOpen::onPress)
    {
        table->begin(control);
        open = true;
    }
}

void Gesturer::drag(juce::Point<float> at, juce::ModifierKeys mods)
{
    if (!pressed)
    {
        return;
    }
    moved = true;
    const int steps = table->steps(control);
    float v = 0.0f;
    if (rotary)
    {
        const float angle = std::atan2(at.x - dial.x, dial.y - at.y);
        v = snappedTo(std::clamp((angle - sweepStart) / (sweepEnd - sweepStart), 0.0f, 1.0f), steps);
    }
    else
    {
        const bool nowFine = mods.isShiftDown();
        if (nowFine != fine)
        {
            if (s.fineReanchors)
            {
                anchorValue = lastSent;
                anchorY = at.y;
            }
            fine = nowFine;
        }
        const float pixels = anchorY - at.y;
        if (steps > 1 && s.stepped == SteppedDrag::pixelsPerStep)
        {
            const auto n = static_cast<float>(static_cast<int>(pixels / s.pixelsPerStep));
            v = snappedTo(std::clamp(anchorValue + (n * stepSize()), 0.0f, 1.0f), steps);
        }
        else
        {
            const float ratio = fine ? s.fineRatio : 1.0f;
            v = snappedTo(std::clamp(anchorValue + (pixels / s.dragPixels * ratio), 0.0f, 1.0f), steps);
        }
    }
    send(v);
}

void Gesturer::release()
{
    if (!pressed)
    {
        return;
    }
    // Nothing sent: the click asks to see the value.
    shown = !moved || sameBits(lastSent, anchorValue);
    if (open)
    {
        table->end(control);
    }
    pressed = false;
    open = false;
}

void Gesturer::doubleClick()
{
    setInOneGesture(table->defaultValue(control));
}

void Gesturer::wheel(const juce::MouseWheelDetails& w)
{
    if (pressed)
    {
        return;
    }
    float delta = std::abs(w.deltaX) > std::abs(w.deltaY) ? -w.deltaX : w.deltaY;
    if (w.isReversed)
    {
        delta = -delta;
    }
    if (std::abs(delta) <= 0.0f)
    {
        return;
    }
    const int steps = table->steps(control);
    const float current = table->value(control);
    const float direction = delta > 0.0f ? 1.0f : -1.0f;
    const auto target = [&] -> std::optional<float>
    {
        if (!w.isSmooth)
        {
            // A notch is a notch: the platform's delta differs (Windows 0.23,
            // macOS about 0.04 for one line), so only its sign counts.
            return current + (direction * (steps > 1 ? stepSize() : s.wheelNotch));
        }
        if (steps > 1)
        {
            wheelCarry += delta * s.smoothWheel;
            if (std::abs(wheelCarry) < stepSize())
            {
                return std::nullopt;
            }
            const float oneStep = wheelCarry > 0.0f ? stepSize() : -stepSize();
            wheelCarry = 0.0f;
            return current + oneStep;
        }
        return current + (delta * s.smoothWheel);
    }();
    if (!target.has_value())
    {
        return;
    }
    const float v = snappedTo(std::clamp(target.value_or(current), 0.0f, 1.0f), steps);
    if (!sameBits(v, current))
    {
        setInOneGesture(v);
    }
}

bool Gesturer::key(const juce::KeyPress& k)
{
    const int code = k.getKeyCode();
    const bool shift = k.getModifiers().isShiftDown();
    const int steps = table->steps(control);
    const float current = table->value(control);
    float step = shift ? s.keyFineStep : s.keyStep;
    if (steps > 1)
    {
        step = stepSize();
    }
    const auto target = [&] -> std::optional<float>
    {
        if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)
        {
            return current + step;
        }
        if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey)
        {
            return current - step;
        }
        if (code == juce::KeyPress::pageUpKey)
        {
            return current + (10.0f * step);
        }
        if (code == juce::KeyPress::pageDownKey)
        {
            return current - (10.0f * step);
        }
        if (code == juce::KeyPress::homeKey)
        {
            return 0.0f;
        }
        if (code == juce::KeyPress::endKey)
        {
            return 1.0f;
        }
        if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
        {
            return table->defaultValue(control);
        }
        return std::nullopt;
    }();
    if (!target.has_value())
    {
        return false;
    }
    const float v = snappedTo(std::clamp(target.value_or(current), 0.0f, 1.0f), steps);
    if (!sameBits(v, current))
    {
        setInOneGesture(v);
    }
    return true;
}

void Gesturer::setInOneGesture(float v)
{
    table->begin(control);
    table->set(control, v);
    table->end(control);
    lastSent = v;
}

void Gesturer::send(float v)
{
    if (sameBits(v, lastSent))
    {
        return;
    }
    if (!open)
    {
        table->begin(control);
        open = true;
    }
    table->set(control, v);
    lastSent = v;
}

float Gesturer::stepSize() const
{
    const int steps = table->steps(control);
    return steps > 1 ? 1.0f / static_cast<float>(steps - 1) : 0.0f;
}

// ---------------------------------------------------------------------------
// Accessibility

namespace
{

class ControlValue final : public juce::AccessibilityValueInterface
{
public:
    explicit ControlValue(ThemedControl& c) : control(&c) {}

    [[nodiscard]] bool isReadOnly() const override
    {
        return control->role() == ThemedControl::Role::menu;
    }
    [[nodiscard]] double getCurrentValue() const override
    {
        return control->model().value(control->index());
    }
    [[nodiscard]] juce::String getCurrentValueAsString() const override
    {
        const auto& m = control->model();
        return m.text(control->index(), m.value(control->index()));
    }
    void setValue(double v) override
    {
        control->gestures().setInOneGesture(std::clamp(static_cast<float>(v), 0.0f, 1.0f));
    }
    void setValueAsString(const juce::String& t) override
    {
        const auto v = control->model().parse(control->index(), t);
        if (v.has_value())
        {
            setValue(v.value_or(0.0f));
        }
    }
    [[nodiscard]] AccessibleValueRange getRange() const override
    {
        const int steps = control->model().steps(control->index());
        const double interval = steps > 1 ? 1.0 / static_cast<double>(steps - 1) : 0.0;
        return {{.min = 0.0, .max = 1.0}, interval};
    }

private:
    ThemedControl* control;
};

juce::AccessibilityRole roleOf(ThemedControl::Role r)
{
    switch (r)
    {
    case ThemedControl::Role::knob:
    case ThemedControl::Role::fader:
    case ThemedControl::Role::stepper:
        return juce::AccessibilityRole::slider;
    case ThemedControl::Role::toggle:
        return juce::AccessibilityRole::toggleButton;
    case ThemedControl::Role::menu:
        return juce::AccessibilityRole::comboBox;
    }
    return juce::AccessibilityRole::slider;
}

class ControlHandler final : public juce::AccessibilityHandler
{
public:
    ControlHandler(ThemedControl& c, juce::AccessibilityActions offered)
        : juce::AccessibilityHandler(c, roleOf(c.role()), std::move(offered),
                                     Interfaces{std::make_unique<ControlValue>(c)}),
          control(&c)
    {
    }

    [[nodiscard]] juce::AccessibleState getCurrentState() const override
    {
        auto state = juce::AccessibilityHandler::getCurrentState();
        if (control->role() == ThemedControl::Role::toggle)
        {
            state = state.withCheckable();
            if (control->model().value(control->index()) >= 0.5f)
            {
                state = state.withChecked();
            }
        }
        return state;
    }

private:
    ThemedControl* control;
};

} // namespace

// ---------------------------------------------------------------------------
// The components

ThemedControl::ThemedControl(DesignRows& r, std::size_t index, const Theme& theme, const Interaction& settings,
                             Role role)
    : shownValue(r.value(index)), rows(&r), control(index), look(&theme), kind(role), gesturer(r, index, settings)
{
    setWantsKeyboardFocus(true);
    setTitle(r.name(index));
}

bool ThemedControl::update()
{
    const float v = rows->value(control);
    if (sameBits(v, shownValue))
    {
        return false;
    }
    shownValue = v;
    return true;
}

void ThemedControl::showFocus(bool on)
{
    focusShown = on;
}

void ThemedControl::mouseDown(const juce::MouseEvent& e)
{
    gesturer.press(e.position, e.mods, centre());
}

void ThemedControl::mouseDrag(const juce::MouseEvent& e)
{
    gesturer.drag(e.position, e.mods);
}

void ThemedControl::mouseUp(const juce::MouseEvent& /*e*/)
{
    gesturer.release();
}

void ThemedControl::mouseDoubleClick(const juce::MouseEvent& /*e*/)
{
    gesturer.doubleClick();
}

void ThemedControl::mouseWheelMove(const juce::MouseEvent& /*e*/, const juce::MouseWheelDetails& w)
{
    gesturer.wheel(w);
}

bool ThemedControl::keyPressed(const juce::KeyPress& k)
{
    return gesturer.key(k);
}

void ThemedControl::focusGained(FocusChangeType /*cause*/)
{
    focusShown = true;
    repaint();
}

void ThemedControl::focusLost(FocusChangeType /*cause*/)
{
    focusShown = false;
    repaint();
}

std::unique_ptr<juce::AccessibilityHandler> ThemedControl::createAccessibilityHandler()
{
    juce::AccessibilityActions actions;
    if (kind == Role::toggle)
    {
        const auto flip = [this]
        {
            gesturer.setInOneGesture(rows->value(control) >= 0.5f ? 0.0f : 1.0f);
        };
        actions.addAction(juce::AccessibilityActionType::toggle, flip);
        actions.addAction(juce::AccessibilityActionType::press, flip);
    }
    if (kind == Role::menu)
    {
        actions.addAction(juce::AccessibilityActionType::showMenu, [] {});
        actions.addAction(juce::AccessibilityActionType::press, [] {});
    }
    return std::make_unique<ControlHandler>(*this, std::move(actions));
}

void ThemedControl::paintFocus(juce::Graphics& g, juce::Rectangle<float> around) const
{
    if (!focusShown)
    {
        return;
    }
    g.setColour(look->colour.focus);
    g.drawRoundedRectangle(around.reduced(1.0f), std::max(look->size.corner, 2.0f), 2.0f);
}

juce::Point<float> ThemedControl::centre() const
{
    return getLocalBounds().toFloat().getCentre();
}

namespace
{

/// The caption above and the value below a control, as every control draws
/// them.
void drawCaption(juce::Graphics& g, const Theme& t, const juce::String& name, juce::Rectangle<float> area)
{
    g.setColour(t.colour.label);
    g.setFont(t.captionFont());
    g.drawFittedText(t.caption(name), area.toNearestInt(), juce::Justification::centred, 1, 0.8f);
}

void drawValue(juce::Graphics& g, const Theme& t, const juce::String& text, juce::Rectangle<float> area)
{
    g.setColour(t.colour.value);
    g.setFont(t.valueFont());
    g.drawFittedText(text, area.toNearestInt(), juce::Justification::centred, 1, 0.75f);
}

juce::Path arcPath(juce::Point<float> c, float radius, float from, float to)
{
    juce::Path p;
    p.addCentredArc(c.x, c.y, radius, radius, 0.0f, from, to, true);
    return p;
}

} // namespace

ThemedKnob::ThemedKnob(DesignRows& r, std::size_t index, const Theme& theme, const Interaction& settings)
    : ThemedControl(r, index, theme, settings, Role::knob)
{
    setSize(64, 84);
}

juce::Rectangle<float> ThemedKnob::dialArea() const
{
    const auto b = getLocalBounds().toFloat();
    const float side = std::min(b.getWidth(), b.getHeight() - 32.0f);
    return juce::Rectangle<float>(side, side).withCentre({b.getCentreX(), 16.0f + (side * 0.5f)});
}

juce::Point<float> ThemedKnob::centre() const
{
    return dialArea().getCentre();
}

void ThemedKnob::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    const auto dial = dialArea();
    const auto mid = dial.getCentre();
    const float v = shownValue;
    const float angle = sweepStart + ((sweepEnd - sweepStart) * v);
    const bool bipolar = isBipolar(model(), index());
    const float arcFrom = bipolar ? 0.0f : sweepStart;

    drawCaption(g, t, model().name(index()), b.withHeight(15.0f));

    switch (t.knob)
    {
    case KnobShape::slab:
    {
        const float r = (dial.getWidth() * 0.5f) - (t.size.arcWidth * 0.5f) - 1.0f;
        const juce::PathStrokeType stroke(t.size.arcWidth, juce::PathStrokeType::mitered, juce::PathStrokeType::butt);
        g.setColour(c.track);
        g.strokePath(arcPath(mid, r, sweepStart, sweepEnd), stroke);
        g.setColour(c.accent);
        g.strokePath(arcPath(mid, r, std::min(arcFrom, angle), std::max(arcFrom, angle)), stroke);
        const auto body = dial.reduced(t.size.arcWidth + 5.0f);
        g.setColour(c.knobBody);
        g.fillRect(body);
        const float len = (body.getWidth() * 0.5f) - 2.0f;
        const juce::Point<float> tip(mid.x + (len * std::sin(angle)), mid.y - (len * std::cos(angle)));
        g.setColour(c.pointer);
        g.drawLine({mid, tip}, 4.0f);
        break;
    }
    case KnobShape::cap:
    {
        const float r = (dial.getWidth() * 0.5f) - 2.5f;
        const juce::PathStrokeType stroke(t.size.arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour(c.track);
        g.strokePath(arcPath(mid, r, sweepStart, sweepEnd), stroke);
        g.setColour(c.accent);
        g.strokePath(arcPath(mid, r, std::min(arcFrom, angle), std::max(arcFrom, angle)), stroke);
        const auto cap = dial.reduced(8.0f);
        g.setGradientFill(juce::ColourGradient(c.knobBody.brighter(0.25f), cap.getTopLeft(), c.knobBody.darker(0.3f),
                                               cap.getBottomRight(), false));
        g.fillEllipse(cap);
        g.setColour(c.knobEdge);
        g.drawEllipse(cap, 1.0f);
        const float outer = (cap.getWidth() * 0.5f) - 3.0f;
        const float inner = outer * 0.45f;
        const juce::Point<float> from(mid.x + (inner * std::sin(angle)), mid.y - (inner * std::cos(angle)));
        const juce::Point<float> to(mid.x + (outer * std::sin(angle)), mid.y - (outer * std::cos(angle)));
        g.setColour(c.pointer);
        g.drawLine({from, to}, 2.5f);
        break;
    }
    case KnobShape::line:
    {
        const float r = (dial.getWidth() * 0.5f) - 2.0f;
        const juce::PathStrokeType stroke(t.size.arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::butt);
        g.setColour(c.track);
        g.strokePath(arcPath(mid, r, sweepStart, sweepEnd), juce::PathStrokeType(1.0f));
        g.setColour(c.accent);
        g.strokePath(arcPath(mid, r, std::min(arcFrom, angle), std::max(arcFrom, angle)), stroke);
        const auto face = dial.reduced(7.0f);
        g.setColour(c.knobBody);
        g.fillEllipse(face);
        g.setColour(c.knobEdge);
        g.drawEllipse(face, t.size.rule);
        for (const float tick : {sweepStart, 0.0f, sweepEnd})
        {
            const float a = r + 3.0f;
            const float b2 = r + 6.0f;
            g.drawLine({mid.x + (a * std::sin(tick)), mid.y - (a * std::cos(tick)), mid.x + (b2 * std::sin(tick)),
                        mid.y - (b2 * std::cos(tick))},
                       1.0f);
        }
        const float len = (face.getWidth() * 0.5f) - 2.0f;
        g.setColour(c.pointer);
        g.drawLine({mid, {mid.x + (len * std::sin(angle)), mid.y - (len * std::cos(angle))}}, 1.5f);
        g.fillEllipse(juce::Rectangle<float>(4.0f, 4.0f).withCentre(mid));
        break;
    }
    }

    drawValue(g, t, model().text(index(), v), b.withTop(b.getBottom() - 15.0f));
    paintFocus(g, b);
}

ThemedFader::ThemedFader(DesignRows& r, std::size_t index, const Theme& theme, const Interaction& settings)
    : ThemedControl(r, index, theme, settings, Role::fader)
{
    setSize(44, 140);
}

void ThemedFader::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    drawCaption(g, t, model().name(index()), b.withHeight(15.0f));
    const auto slot = b.withTrimmedTop(20.0f).withTrimmedBottom(22.0f);
    const float x = slot.getCentreX();
    const float thumbH = t.knob == KnobShape::slab ? 10.0f : 8.0f;
    const float travel = slot.getHeight() - thumbH;
    const float y = slot.getY() + (thumbH * 0.5f) + (travel * (1.0f - shownValue));
    const float w = t.knob == KnobShape::line ? 2.0f : t.size.arcWidth;

    g.setColour(c.track);
    g.fillRoundedRectangle(juce::Rectangle<float>(w, slot.getHeight()).withCentre(slot.getCentre()), w * 0.5f);
    g.setColour(c.accent);
    g.fillRect(juce::Rectangle<float>(x - (w * 0.5f), y, w, slot.getBottom() - y));

    const auto thumb = juce::Rectangle<float>(slot.getWidth() - 10.0f, thumbH).withCentre({x, y});
    switch (t.knob)
    {
    case KnobShape::slab:
        g.setColour(c.knobBody);
        g.fillRect(thumb);
        g.setColour(c.pointer);
        g.fillRect(thumb.withSizeKeepingCentre(thumb.getWidth(), 3.0f));
        break;
    case KnobShape::cap:
        g.setColour(c.knobBody.brighter(0.15f));
        g.fillRoundedRectangle(thumb, 3.0f);
        g.setColour(c.knobEdge);
        g.drawRoundedRectangle(thumb, 3.0f, 1.0f);
        g.setColour(c.pointer);
        g.drawLine(thumb.getX() + 3.0f, y, thumb.getRight() - 3.0f, y, 2.0f);
        break;
    case KnobShape::line:
        g.setColour(c.knobBody);
        g.fillRect(thumb);
        g.setColour(c.knobEdge);
        g.drawRect(thumb, t.size.rule);
        g.drawLine(thumb.getX(), y, thumb.getRight(), y, 1.0f);
        break;
    }
    drawValue(g, t, model().text(index(), shownValue), b.withTop(b.getBottom() - 16.0f));
    paintFocus(g, b);
}

ThemedStepper::ThemedStepper(DesignRows& r, std::size_t index, const Theme& theme, const Interaction& settings)
    : ThemedControl(r, index, theme, settings, Role::stepper)
{
    setSize(86, 44);
}

void ThemedStepper::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    drawCaption(g, t, model().name(index()), b.withHeight(15.0f));
    const auto box = b.withTrimmedTop(18.0f).reduced(1.0f, 0.0f);
    switch (t.knob)
    {
    case KnobShape::slab:
        g.setColour(c.lcdBack);
        g.fillRect(box);
        g.setColour(c.panelEdge);
        g.drawRect(box, t.size.rule);
        break;
    case KnobShape::cap:
        g.setColour(c.background);
        g.fillRoundedRectangle(box, t.size.corner * 0.5f);
        g.setColour(c.panelEdge);
        g.drawRoundedRectangle(box, t.size.corner * 0.5f, 1.0f);
        break;
    case KnobShape::line:
        g.setColour(c.knobBody);
        g.fillRoundedRectangle(box, t.size.corner);
        g.setColour(c.knobEdge);
        g.drawRoundedRectangle(box, t.size.corner, t.size.rule);
        break;
    }
    auto inner = box.reduced(4.0f, 2.0f);
    const auto arrows = inner.removeFromRight(10.0f);
    juce::Path up;
    up.addTriangle(arrows.getX(), arrows.getCentreY() - 2.0f, arrows.getRight(), arrows.getCentreY() - 2.0f,
                   arrows.getCentreX(), arrows.getCentreY() - 8.0f);
    juce::Path down;
    down.addTriangle(arrows.getX(), arrows.getCentreY() + 2.0f, arrows.getRight(), arrows.getCentreY() + 2.0f,
                     arrows.getCentreX(), arrows.getCentreY() + 8.0f);
    g.setColour(c.accent);
    g.fillPath(up);
    g.fillPath(down);
    g.setColour(t.knob == KnobShape::slab ? c.lcdText : c.value);
    g.setFont(t.valueFont());
    g.drawFittedText(model().text(index(), shownValue), inner.toNearestInt(), juce::Justification::centred, 1, 0.75f);
    paintFocus(g, b);
}

ThemedToggle::ThemedToggle(DesignRows& r, std::size_t index, const Theme& theme, const Interaction& settings)
    : ThemedControl(r, index, theme, settings, Role::toggle)
{
    setSize(76, 26);
}

void ThemedToggle::mouseUp(const juce::MouseEvent& e)
{
    ThemedControl::mouseUp(e);
    // A toggle's click flips it; nothing was sent by the press.
    if (gestures().clickedToShow())
    {
        gestures().setInOneGesture(model().value(index()) >= 0.5f ? 0.0f : 1.0f);
    }
}

void ThemedToggle::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    const bool on = shownValue >= 0.5f;
    const auto name = t.caption(model().name(index()));
    switch (t.toggle)
    {
    case SwitchShape::block:
    {
        const auto box = b.reduced(1.0f);
        g.setColour(on ? c.accent : c.track);
        g.fillRect(box);
        g.setColour(c.panelEdge);
        g.drawRect(box, t.size.rule);
        g.setColour(on ? c.onAccent : c.label);
        g.setFont(t.captionFont());
        g.drawFittedText(name + (on ? " ON" : " OFF"), box.toNearestInt(), juce::Justification::centred, 1, 0.8f);
        break;
    }
    case SwitchShape::led:
    {
        const auto lamp = juce::Rectangle<float>(10.0f, 10.0f).withCentre({b.getX() + 10.0f, b.getCentreY()});
        if (on)
        {
            g.setColour(c.accent.withAlpha(0.3f));
            g.fillEllipse(lamp.expanded(3.0f));
        }
        g.setColour(on ? c.accent : c.track);
        g.fillEllipse(lamp);
        g.setColour(c.label);
        g.setFont(t.captionFont());
        g.drawFittedText(name, b.withTrimmedLeft(20.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        break;
    }
    case SwitchShape::box:
    {
        const auto box = juce::Rectangle<float>(13.0f, 13.0f).withCentre({b.getX() + 9.0f, b.getCentreY()});
        g.setColour(on ? c.accent : c.knobBody);
        g.fillRoundedRectangle(box, 2.0f);
        g.setColour(on ? c.accent : c.knobEdge);
        g.drawRoundedRectangle(box, 2.0f, t.size.rule);
        if (on)
        {
            juce::Path tick;
            tick.startNewSubPath(box.getX() + 3.0f, box.getCentreY());
            tick.lineTo(box.getCentreX() - 1.0f, box.getBottom() - 3.5f);
            tick.lineTo(box.getRight() - 3.0f, box.getY() + 3.0f);
            g.setColour(c.onAccent);
            g.strokePath(tick, juce::PathStrokeType(1.8f));
        }
        g.setColour(c.label);
        g.setFont(t.captionFont());
        g.drawFittedText(name, b.withTrimmedLeft(20.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        break;
    }
    }
    paintFocus(g, b);
}

ThemedMenuButton::ThemedMenuButton(DesignRows& r, std::size_t index, const Theme& theme, const Interaction& settings)
    : ThemedControl(r, index, theme, settings, Role::menu)
{
    setSize(120, 44);
}

void ThemedMenuButton::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    drawCaption(g, t, model().name(index()), b.withHeight(15.0f));
    const auto box = b.withTrimmedTop(18.0f).reduced(1.0f, 0.0f);
    const bool slab = t.knob == KnobShape::slab;
    g.setColour(slab ? c.knobBody : c.knobBody.interpolatedWith(c.panel, 0.4f));
    g.fillRoundedRectangle(box, t.size.corner * 0.5f);
    g.setColour(c.panelEdge);
    g.drawRoundedRectangle(box, t.size.corner * 0.5f, t.size.rule * 0.75f);
    auto inner = box.reduced(6.0f, 2.0f);
    const auto arrow = inner.removeFromRight(9.0f);
    juce::Path down;
    down.addTriangle(arrow.getX(), arrow.getCentreY() - 3.0f, arrow.getRight(), arrow.getCentreY() - 3.0f,
                     arrow.getCentreX(), arrow.getCentreY() + 3.0f);
    g.setColour(c.accent);
    g.fillPath(down);
    g.setColour(slab ? c.pointer : c.value);
    g.setFont(t.valueFont());
    g.drawFittedText(model().text(index(), shownValue), inner.toNearestInt(), juce::Justification::centredLeft, 1,
                     0.75f);
    paintFocus(g, b);
}

PopupSheet::PopupSheet(const Theme& theme, std::vector<Column> columns, juce::String ticked)
    : look(&theme), cols(std::move(columns)), tick(std::move(ticked))
{
    std::size_t tallest = 0;
    for (const auto& col : cols)
    {
        tallest = std::max(tallest, static_cast<std::size_t>(col.entries.size()));
    }
    setSize((static_cast<int>(cols.size()) * 132) + 8, (static_cast<int>(tallest) * 18) + 52);
}

void PopupSheet::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    const bool dark = luminance(c.panel) < 0.2;
    const auto face = dark ? c.panel.brighter(0.1f) : c.knobBody;
    g.setColour(face);
    g.fillRoundedRectangle(b, t.size.corner * 0.5f);
    g.setColour(c.panelEdge);
    g.drawRoundedRectangle(b.reduced(0.5f), t.size.corner * 0.5f, t.size.rule);

    // The "-" entry above the columns.
    g.setFont(t.valueFont());
    g.setColour(c.value);
    g.drawText("-", b.withHeight(22.0f).reduced(12.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
    float x = 4.0f;
    for (const auto& col : cols)
    {
        auto area = juce::Rectangle<float>(x, 24.0f, 132.0f, b.getHeight() - 28.0f);
        auto head = area.removeFromTop(20.0f);
        if (t.knob == KnobShape::slab)
        {
            g.setColour(c.panelEdge);
            g.fillRect(head.reduced(2.0f, 1.0f));
            g.setColour(c.panel);
        }
        else
        {
            g.setColour(c.heading);
        }
        g.setFont(t.headingFont());
        g.drawText(t.caption(col.heading), head.reduced(8.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
        if (t.knob != KnobShape::slab)
        {
            g.setColour(c.accent);
            g.fillRect(head.removeFromBottom(1.5f).reduced(8.0f, 0.0f));
        }
        g.setFont(t.valueFont());
        for (const auto& e : col.entries)
        {
            const auto line = area.removeFromTop(18.0f);
            if (e == tick)
            {
                g.setColour(c.accent);
                g.fillRect(line.reduced(4.0f, 1.0f));
                g.setColour(c.onAccent);
            }
            else
            {
                g.setColour(c.value);
            }
            g.drawText(e, line.reduced(12.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
        }
        x += 132.0f;
        if (x < b.getWidth() - 10.0f)
        {
            g.setColour(c.panelEdge.withAlpha(0.5f));
            g.drawVerticalLine(static_cast<int>(x), 26.0f, b.getHeight() - 6.0f);
        }
    }
}

ThemedLcd::ThemedLcd(const Theme& theme, juce::String title, std::vector<Line> lines, int selected, bool enabled)
    : look(&theme), heading(std::move(title)), page(std::move(lines)), chosen(selected), on(enabled)
{
    setSize(260, 30 + (static_cast<int>(page.size()) * 19) + 26);
}

void ThemedLcd::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    auto b = getLocalBounds().toFloat();
    g.setColour(c.lcdBack);
    g.fillRoundedRectangle(b, t.size.corner);
    g.setColour(c.panelEdge);
    g.drawRoundedRectangle(b.reduced(0.5f), t.size.corner, t.size.rule);
    b = b.reduced(8.0f, 6.0f);

    auto top = b.removeFromTop(22.0f);
    const auto box = top.removeFromRight(14.0f).withSizeKeepingCentre(12.0f, 12.0f);
    g.setColour(c.lcdText);
    g.drawRect(box, 1.0f);
    if (on)
    {
        g.fillRect(box.reduced(3.0f));
    }
    g.setFont(t.lcdFont());
    g.drawText(t.caption(heading), top.toNearestInt(), juce::Justification::centredLeft);
    g.setColour(c.lcdDim);
    g.fillRect(b.removeFromTop(1.0f));
    b.removeFromTop(4.0f);

    for (std::size_t i = 0; i < page.size(); ++i)
    {
        const auto line = b.removeFromTop(19.0f);
        const bool sel = std::cmp_equal(i, chosen);
        if (sel)
        {
            g.setColour(c.lcdSelect);
            g.fillRect(line);
        }
        g.setColour(sel ? c.lcdSelectText : c.lcdDim);
        g.drawText(page[i].name, line.reduced(4.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
        g.setColour(sel ? c.lcdSelectText : c.lcdText);
        g.drawText(page[i].value, line.reduced(4.0f, 0.0f).toNearestInt(), juce::Justification::centredRight);
    }
    g.setColour(c.lcdDim);
    g.drawText("137: Glass pad *", b.removeFromBottom(18.0f).toNearestInt(), juce::Justification::centredLeft);
}

ThemedMeter::ThemedMeter(const Theme& theme, float left, float right, bool overLeft, bool overRight)
    : look(&theme), l(left), r(right), ol(overLeft), orr(overRight)
{
    setSize(34, 150);
}

void ThemedMeter::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    const auto bar = [&](float level, bool over, juce::Rectangle<float> area)
    {
        const auto lamp = area.removeFromTop(8.0f);
        g.setColour(over ? c.meterOver : c.track);
        g.fillRect(lamp);
        area.removeFromTop(3.0f);
        g.setColour(c.track);
        g.fillRect(area);
        const float db = level > 0.0f ? 20.0f * std::log10(level) : -100.0f;
        const float lit = std::clamp((db + 60.0f) / 66.0f, 0.0f, 1.0f);
        if (t.size.segmentedMeter)
        {
            constexpr int segments = 20;
            const float h = area.getHeight() / static_cast<float>(segments);
            for (int s = 0; s < segments; ++s)
            {
                const float at = static_cast<float>(s) / static_cast<float>(segments);
                if (at >= lit)
                {
                    break;
                }
                g.setColour(s >= segments - 4 ? c.meterHigh : c.meterLow);
                g.fillRect(area.getX(), area.getBottom() - (h * static_cast<float>(s + 1)) + 1.0f, area.getWidth(),
                           h - 2.0f);
            }
        }
        else
        {
            const auto fill = area.withTrimmedTop(area.getHeight() * (1.0f - lit));
            g.setGradientFill(juce::ColourGradient(c.meterHigh, area.getX(), area.getY(), c.meterLow, area.getX(),
                                                   area.getBottom(), false));
            g.fillRect(fill);
        }
    };
    const float w = (b.getWidth() - 6.0f) * 0.5f;
    bar(l, ol, b.withWidth(w));
    bar(r, orr, b.withTrimmedLeft(w + 6.0f));
}

ThemedKeyboard::ThemedKeyboard(const Theme& theme, int octaves, std::vector<int> held)
    : look(&theme), span(octaves), down(std::move(held))
{
    setSize((span * 7 * 18) + 1, 70);
}

void ThemedKeyboard::paint(juce::Graphics& g)
{
    const auto& c = look->colour;
    const auto b = getLocalBounds().toFloat();
    const float w = (b.getWidth() - 1.0f) / static_cast<float>(span * 7);
    constexpr std::array<int, 7> whites{0, 2, 4, 5, 7, 9, 11};
    constexpr std::array<int, 5> blacks{1, 3, 6, 8, 10};
    constexpr std::array<float, 5> blackAt{1.0f, 2.0f, 4.0f, 5.0f, 6.0f};
    const auto held = [&](int note)
    {
        return std::ranges::find(down, note) != down.end();
    };
    for (int o = 0; o < span; ++o)
    {
        for (std::size_t k = 0; k < whites.size(); ++k)
        {
            const auto key =
                juce::Rectangle<float>(w * static_cast<float>((o * 7) + static_cast<int>(k)), 0.0f, w, b.getHeight());
            g.setColour(held((o * 12) + whites[k]) ? c.keyDown : c.keyWhite);
            g.fillRect(key);
            g.setColour(c.keyBlack);
            g.drawRect(key, 1.0f);
        }
    }
    for (int o = 0; o < span; ++o)
    {
        for (std::size_t k = 0; k < blacks.size(); ++k)
        {
            const float x = (w * ((static_cast<float>(o) * 7.0f) + blackAt[k])) - (w * 0.32f);
            const auto key = juce::Rectangle<float>(x, 0.0f, w * 0.64f, b.getHeight() * 0.6f);
            g.setColour(held((o * 12) + blacks[k]) ? c.keyDown : c.keyBlack);
            g.fillRect(key);
        }
    }
}

ThemedWheel::ThemedWheel(const Theme& theme, juce::String caption, float position, bool centred)
    : look(&theme), name(std::move(caption)), pos(position), centre(centred)
{
    setSize(28, 90);
}

void ThemedWheel::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    auto b = getLocalBounds().toFloat();
    const auto label = b.removeFromBottom(16.0f);
    const auto slot = b.reduced(2.0f, 0.0f);
    g.setColour(c.panelEdge);
    g.fillRoundedRectangle(slot, t.size.corner * 0.5f);
    const auto body = slot.reduced(3.0f);
    g.setColour(c.wheel);
    g.fillRoundedRectangle(body, t.size.corner * 0.5f);
    // Ridges that move with the wheel.
    g.setColour(c.wheelRidge);
    for (int i = 0; i < 12; ++i)
    {
        const float y = body.getY() + std::fmod((static_cast<float>(i) * 7.0f) + (pos * 40.0f), body.getHeight());
        g.drawHorizontalLine(static_cast<int>(y), body.getX() + 2.0f, body.getRight() - 2.0f);
    }
    const float y = body.getY() + (body.getHeight() * (1.0f - pos));
    g.setColour(c.accent);
    g.fillRect(juce::Rectangle<float>(body.getWidth(), 4.0f).withCentre({body.getCentreX(), y}));
    if (centre)
    {
        g.setColour(c.label);
        g.drawHorizontalLine(static_cast<int>(body.getCentreY()), slot.getX() - 2.0f, slot.getX());
    }
    g.setColour(c.label);
    g.setFont(t.captionFont());
    g.drawFittedText(t.caption(name), label.toNearestInt(), juce::Justification::centred, 1, 0.7f);
}

ThemedPanel::ThemedPanel(const Theme& theme, juce::String title) : look(&theme), heading(std::move(title)) {}

juce::Rectangle<int> ThemedPanel::content() const
{
    return getLocalBounds().withTrimmedTop(28).reduced(8, 6);
}

void ThemedPanel::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    g.setColour(c.panel);
    g.fillRoundedRectangle(b, t.size.corner);
    switch (t.knob)
    {
    case KnobShape::slab:
    {
        const auto bar = b.withHeight(22.0f);
        g.setColour(c.panelEdge);
        g.fillRect(bar);
        g.drawRect(b, t.size.rule);
        g.setColour(c.panel);
        g.setFont(t.headingFont());
        g.drawText(t.caption(heading), bar.reduced(8.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
        break;
    }
    case KnobShape::cap:
    {
        g.setColour(c.panelEdge);
        g.drawRoundedRectangle(b.reduced(0.5f), t.size.corner, t.size.rule);
        g.setColour(c.heading);
        g.setFont(t.headingFont());
        const auto title = b.withHeight(24.0f).reduced(10.0f, 0.0f);
        g.drawText(t.caption(heading), title.toNearestInt(), juce::Justification::centredLeft);
        g.setColour(c.accent);
        g.fillRect(juce::Rectangle<float>(title.getX(), title.getBottom() - 2.0f, 18.0f, 2.0f));
        break;
    }
    case KnobShape::line:
    {
        g.setColour(c.panelEdge);
        g.drawRoundedRectangle(b.reduced(0.5f), t.size.corner, t.size.rule);
        g.setFont(t.headingFont());
        const auto title = b.withHeight(22.0f).reduced(10.0f, 0.0f);
        g.setColour(c.heading);
        g.drawText(t.caption(heading), title.toNearestInt(), juce::Justification::centredLeft);
        g.drawHorizontalLine(22, b.getX() + 10.0f, b.getRight() - 10.0f);
        break;
    }
    }
}

// ---------------------------------------------------------------------------
// The sheets

namespace
{

std::vector<PopupSheet::Column> destinations()
{
    const auto column = [](const char* heading, const char* entries)
    {
        return PopupSheet::Column{.heading = heading, .entries = juce::StringArray::fromTokens(entries, "|", "")};
    };
    return {
        column("Oscillators", "Pitch A|Pitch B|Phase A|Phase B|Volume A1|Volume A2|Volume B1|Volume B2|Detune A|"
                              "Detune B|Stereo A|Stereo B"),
        column("Filters", "Cutoff A|Cutoff B|Resonance A|Resonance B|Cutoff (both)|Resonance (both)"),
        column("Misc", "Mix A|Mix B|Pan A|Pan B|LFO 1 rate|LFO 2 rate|LFO 1 gain|LFO 2 gain|Arp gate"),
    };
}

std::vector<ThemedLcd::Line> delayPage()
{
    return {
        {.name = "Delay L", .value = "1/8 D"},          {.name = "Delay R", .value = "1/4"},
        {.name = "Feedback", .value = "42 %"},          {.name = "Cutoff (low)", .value = "180 Hz"},
        {.name = "Cutoff (high)", .value = "9.40 kHz"}, {.name = "Dry/Wet", .value = "28 %"},
    };
}

template <typename T>
T& place(std::vector<std::unique_ptr<juce::Component>>& parts, juce::Component& parent, std::unique_ptr<T> c, int x,
         int y)
{
    auto& ref = *c;
    ref.setTopLeftPosition(x, y);
    parent.addAndMakeVisible(ref);
    parts.push_back(std::move(c));
    return ref;
}

} // namespace

ComponentSheet::ComponentSheet(DesignRows& rows, const Theme& theme, const Interaction& settings) : look(&theme)
{
    setSize(980, 640);
    rows.setFromHost(row::phase, 0.0f);
    rows.setFromHost(row::volume, 0.62f);
    rows.setFromHost(row::detune, 1.0f);
    rows.setFromHost(row::cutoff, 0.45f);
    rows.setFromHost(row::pan, 0.3f);
    rows.setFromHost(row::attack, 0.2f);
    rows.setFromHost(row::sustain, 0.75f);
    rows.setFromHost(row::octave, 0.625f);
    rows.setFromHost(row::voices, 0.5f);
    rows.setFromHost(row::retrig, 0.0f);
    rows.setFromHost(row::invert, 1.0f);
    rows.setFromHost(row::filterType, 1.0f / 3.0f);

    int x = 16;
    for (const auto i : {row::phase, row::volume, row::detune, row::cutoff, row::pan})
    {
        auto& k = place(parts, *this, std::make_unique<ThemedKnob>(rows, i, theme, settings), x, 34);
        k.showFocus(i == row::cutoff);
        x += 72;
    }
    notes.emplace_back(juce::Rectangle<int>(16, 10, 360, 18), "knob: 0, 0.62, 1, focused, bipolar");
    place(parts, *this, std::make_unique<ThemedFader>(rows, row::attack, theme, settings), 400, 34);
    place(parts, *this, std::make_unique<ThemedFader>(rows, row::sustain, theme, settings), 452, 34);
    notes.emplace_back(juce::Rectangle<int>(400, 10, 120, 18), "faders");

    place(parts, *this, std::make_unique<ThemedStepper>(rows, row::octave, theme, settings), 540, 34);
    place(parts, *this, std::make_unique<ThemedStepper>(rows, row::voices, theme, settings), 640, 34);
    place(parts, *this, std::make_unique<ThemedStepper>(rows, row::wave, theme, settings), 740, 34);
    notes.emplace_back(juce::Rectangle<int>(540, 10, 300, 18), "steppers and selector");
    place(parts, *this, std::make_unique<ThemedToggle>(rows, row::retrig, theme, settings), 540, 104);
    place(parts, *this, std::make_unique<ThemedToggle>(rows, row::invert, theme, settings), 640, 104);
    notes.emplace_back(juce::Rectangle<int>(540, 84, 200, 18), "toggles: off, on");
    place(parts, *this, std::make_unique<ThemedMenuButton>(rows, row::filterType, theme, settings), 740, 98);
    notes.emplace_back(juce::Rectangle<int>(740, 84, 200, 18), "menu button");

    place(parts, *this, std::make_unique<ThemedLcd>(theme, "Delay", delayPage(), 2, true), 16, 200);
    notes.emplace_back(juce::Rectangle<int>(16, 176, 260, 18), "LCD: a page, one line selected");
    place(parts, *this, std::make_unique<ThemedMeter>(theme, 0.5f, 1.2f, false, true), 290, 200);
    notes.emplace_back(juce::Rectangle<int>(290, 176, 80, 18), "meter");
    place(parts, *this, std::make_unique<PopupSheet>(theme, destinations(), "Cutoff A"), 350, 200);
    notes.emplace_back(juce::Rectangle<int>(350, 176, 400, 18), "popup with headed columns");

    place(parts, *this, std::make_unique<ThemedWheel>(theme, "Bend", 0.62f, true), 16, 528);
    place(parts, *this, std::make_unique<ThemedWheel>(theme, "Mod", 0.3f, false), 48, 528);
    place(parts, *this, std::make_unique<ThemedKeyboard>(theme, 4, std::vector<int>{12, 16, 19, 22}), 88, 546);
    notes.emplace_back(juce::Rectangle<int>(16, 504, 400, 18), "wheels and keyboard (C, E, G, Bb held)");
}

ComponentSheet::~ComponentSheet()
{
    removeAllChildren();
    parts.clear();
}

void ComponentSheet::paint(juce::Graphics& g)
{
    g.fillAll(look->colour.panel);
    g.setColour(look->colour.label);
    g.setFont(juce::FontOptions(11.0f));
    for (const auto& [area, text] : notes)
    {
        g.drawText(text, area, juce::Justification::centredLeft);
    }
    g.setColour(look->colour.heading);
    g.setFont(look->headingFont());
    g.drawText(look->name, getLocalBounds().removeFromBottom(24).reduced(16, 0), juce::Justification::centredRight);
}

WholePanel::WholePanel(DesignRows& rows, const Theme& theme, const Interaction& settings) : look(&theme)
{
    setSize(1000, 490);
    rows.setFromHost(row::wave, 0.0f);
    rows.setFromHost(row::octave, 0.5f);
    rows.setFromHost(row::voices, 0.5f);
    rows.setFromHost(row::fine, 0.55f);
    rows.setFromHost(row::volume, 0.7f);
    rows.setFromHost(row::phase, 0.0f);
    rows.setFromHost(row::detune, 0.38f);
    rows.setFromHost(row::stereo, 0.8f);
    rows.setFromHost(row::pan, 0.5f);
    rows.setFromHost(row::retrig, 1.0f);
    rows.setFromHost(row::invert, 0.0f);
    rows.setFromHost(row::filterType, 1.0f / 3.0f);
    rows.setFromHost(row::slope, 1.0f);
    rows.setFromHost(row::cutoff, 0.52f);
    rows.setFromHost(row::resonance, 0.35f);
    rows.setFromHost(row::drive, 0.1f);
    rows.setFromHost(row::keytrack, 0.0f);
    rows.setFromHost(row::attack, 0.1f);
    rows.setFromHost(row::decay, 0.55f);
    rows.setFromHost(row::sustain, 0.6f);
    rows.setFromHost(row::release, 0.42f);

    auto& osc = place(parts, *this, std::make_unique<ThemedPanel>(theme, "Oscillator A1"), 10, 10);
    osc.setSize(372, 286);
    {
        const auto in = osc.getBounds().withTrimmedTop(28).reduced(8, 6);
        int x = in.getX();
        for (const auto i : {row::wave, row::octave, row::note, row::voices})
        {
            place(parts, *this, std::make_unique<ThemedStepper>(rows, i, theme, settings), x, in.getY());
            x += 90;
        }
        x = in.getX() - 4;
        for (const auto i : {row::fine, row::volume, row::phase})
        {
            place(parts, *this, std::make_unique<ThemedKnob>(rows, i, theme, settings), x + 22, in.getY() + 54);
            x += 72;
        }
        place(parts, *this, std::make_unique<ThemedToggle>(rows, row::retrig, theme, settings), in.getX() + 250,
              in.getY() + 64);
        place(parts, *this, std::make_unique<ThemedToggle>(rows, row::invert, theme, settings), in.getX() + 250,
              in.getY() + 100);
        x = in.getX() - 4;
        for (const auto i : {row::detune, row::stereo, row::pan})
        {
            place(parts, *this, std::make_unique<ThemedKnob>(rows, i, theme, settings), x + 22, in.getY() + 146);
            x += 72;
        }
    }

    auto& filter = place(parts, *this, std::make_unique<ThemedPanel>(theme, "Filter A"), 392, 10);
    filter.setSize(262, 286);
    {
        const auto in = filter.getBounds().withTrimmedTop(28).reduced(8, 6);
        place(parts, *this, std::make_unique<ThemedMenuButton>(rows, row::filterType, theme, settings), in.getX(),
              in.getY());
        place(parts, *this, std::make_unique<ThemedStepper>(rows, row::slope, theme, settings), in.getX() + 130,
              in.getY());
        int x = in.getX();
        for (const auto i : {row::cutoff, row::resonance, row::drive})
        {
            place(parts, *this, std::make_unique<ThemedKnob>(rows, i, theme, settings), x + 10, in.getY() + 54);
            x += 80;
        }
        place(parts, *this, std::make_unique<ThemedKnob>(rows, row::keytrack, theme, settings), in.getX() + 90,
              in.getY() + 146);
    }

    auto& env = place(parts, *this, std::make_unique<ThemedPanel>(theme, "Amp envelope A"), 664, 10);
    env.setSize(212, 286);
    {
        const auto in = env.getBounds().withTrimmedTop(28).reduced(8, 6);
        int x = in.getX();
        for (const auto i : {row::attack, row::decay, row::sustain, row::release})
        {
            auto& f = place(parts, *this, std::make_unique<ThemedFader>(rows, i, theme, settings), x, in.getY() + 20);
            f.setSize(48, 200);
            x += 49;
        }
    }

    place(parts, *this, std::make_unique<ThemedMeter>(theme, 0.45f, 0.5f, false, false), 886, 46).setSize(36, 250);
    auto& lcd = place(parts, *this, std::make_unique<ThemedLcd>(theme, "Delay", delayPage(), 2, true), 10, 306);
    lcd.setSize(300, lcd.getHeight());
    place(parts, *this, std::make_unique<ThemedWheel>(theme, "Bend", 0.5f, true), 324, 330).setSize(30, 120);
    place(parts, *this, std::make_unique<ThemedWheel>(theme, "Mod", 0.25f, false), 360, 330).setSize(30, 120);
    auto& keys =
        place(parts, *this, std::make_unique<ThemedKeyboard>(theme, 5, std::vector<int>{24, 28, 31}), 402, 330);
    keys.setSize(586, 120);
}

WholePanel::~WholePanel()
{
    removeAllChildren();
    parts.clear();
}

void WholePanel::paint(juce::Graphics& g)
{
    g.fillAll(look->colour.background);
}

std::vector<ThemedControl*> WholePanel::controls() const
{
    std::vector<ThemedControl*> out;
    out.reserve(parts.size());
    for (const auto& p : parts)
    {
        if (auto* c = dynamic_cast<ThemedControl*>(p.get()))
        {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace anoesis::test::gui_design
