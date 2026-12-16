// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "displays.hpp"

#include "read_only_text.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <utility>

namespace anoesis::gui
{

namespace
{

bool sameLevel(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool samePage(const LcdPanel::Page& a, const LcdPanel::Page& b)
{
    if (a.title != b.title || a.selected != b.selected || a.enabled != b.enabled || a.footer != b.footer ||
        a.lines.size() != b.lines.size())
    {
        return false;
    }
    return std::ranges::equal(a.lines, b.lines, [](const LcdPanel::Line& x, const LcdPanel::Line& y)
                              { return x.name == y.name && x.value == y.value; });
}

} // namespace

// ---------------------------------------------------------------------------
// LcdPanel

LcdPanel::LcdPanel(const Theme& theme) : look(&theme)
{
    setSize(260, 132);
}

void LcdPanel::show(Page page)
{
    if (samePage(page, current))
    {
        return;
    }
    current = std::move(page);
    repaint();
}

void LcdPanel::paint(juce::Graphics& g)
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
    if (current.enabled)
    {
        g.fillRect(box.reduced(3.0f));
    }
    g.setFont(t.lcdFont());
    g.drawText(t.caption(current.title), top.toNearestInt(), juce::Justification::centredLeft);
    g.setColour(c.lcdDim);
    g.fillRect(b.removeFromTop(1.0f));
    b.removeFromTop(4.0f);

    const auto footer = b.removeFromBottom(18.0f);
    for (std::size_t i = 0; i < current.lines.size() && b.getHeight() >= 19.0f; ++i)
    {
        const auto line = b.removeFromTop(19.0f);
        const bool sel = std::cmp_equal(i, current.selected);
        if (sel)
        {
            g.setColour(c.lcdSelect);
            g.fillRect(line);
        }
        g.setColour(sel ? c.lcdSelectText : c.lcdDim);
        g.drawText(current.lines[i].name, line.reduced(4.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
        g.setColour(sel ? c.lcdSelectText : c.lcdText);
        g.drawText(current.lines[i].value, line.reduced(4.0f, 0.0f).toNearestInt(), juce::Justification::centredRight);
    }
    g.setColour(c.lcdDim);
    g.drawText(current.footer, footer.toNearestInt(), juce::Justification::centredLeft);
}

// ---------------------------------------------------------------------------
// Meter

Meter::Meter(const Theme& theme) : look(&theme)
{
    setSize(34, 150);
}

bool Meter::show(const Levels& levels)
{
    if (sameLevel(levels.left, current.left) && sameLevel(levels.right, current.right) &&
        levels.overLeft == current.overLeft && levels.overRight == current.overRight)
    {
        return false;
    }
    current = levels;
    return true;
}

void Meter::paint(juce::Graphics& g)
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
                if (static_cast<float>(s) / static_cast<float>(segments) >= lit)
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
            g.setGradientFill(juce::ColourGradient(c.meterHigh, area.getX(), area.getY(), c.meterLow, area.getX(),
                                                   area.getBottom(), false));
            g.fillRect(area.withTrimmedTop(area.getHeight() * (1.0f - lit)));
        }
    };
    const float w = (b.getWidth() - 6.0f) * 0.5f;
    bar(current.left, current.overLeft, b.withWidth(w));
    bar(current.right, current.overRight, b.withTrimmedLeft(w + 6.0f));
}

juce::String Meter::spoken() const
{
    const auto side = [](const char* name, float level, bool over)
    {
        const float db = level > 0.0f ? 20.0f * std::log10(level) : -100.0f;
        const auto words = db < -60.0f ? juce::String("silent") : juce::String(juce::roundToInt(db)) + " dB";
        return juce::String(name) + " " + words + (over ? " over" : "");
    };
    return side("left", current.left, current.overLeft) + ", " + side("right", current.right, current.overRight);
}

std::unique_ptr<juce::AccessibilityHandler> Meter::createAccessibilityHandler()
{
    return readOnlyTextHandler(*this, [this] { return spoken(); });
}

// ---------------------------------------------------------------------------
// Wheel

namespace
{

class WheelValue final : public juce::AccessibilityValueInterface
{
public:
    explicit WheelValue(Wheel& w) : wheel(&w) {}

    [[nodiscard]] bool isReadOnly() const override
    {
        return false;
    }
    [[nodiscard]] double getCurrentValue() const override
    {
        return wheel->position();
    }
    [[nodiscard]] juce::String getCurrentValueAsString() const override
    {
        return juce::String(juce::roundToInt(wheel->position() * 100.0f)) + " %";
    }
    void setValue(double v) override
    {
        wheel->move(static_cast<float>(v));
    }
    void setValueAsString(const juce::String& text) override
    {
        setValue(text.retainCharacters("0123456789.-").getDoubleValue() / 100.0);
    }
    [[nodiscard]] AccessibleValueRange getRange() const override
    {
        return {{.min = 0.0, .max = 1.0}, 0.0};
    }

private:
    Wheel* wheel;
};

} // namespace

Wheel::Wheel(const Theme& theme, juce::String caption, bool centred)
    : look(&theme), name(std::move(caption)), springs(centred), pos(centred ? 0.5f : 0.0f)
{
    setTitle(name);
    setSize(28, 90);
}

void Wheel::setPosition(float p)
{
    pos = std::clamp(p, 0.0f, 1.0f);
    repaint();
}

void Wheel::move(float p)
{
    const float next = std::clamp(p, 0.0f, 1.0f);
    if (sameLevel(next, pos))
    {
        return;
    }
    pos = next;
    repaint();
    if (onMove)
    {
        onMove(pos);
    }
}

juce::Rectangle<float> Wheel::body() const
{
    auto b = getLocalBounds().toFloat();
    b.removeFromBottom(16.0f);
    return b.reduced(2.0f, 0.0f).reduced(3.0f);
}

void Wheel::mouseDown(const juce::MouseEvent& /*e*/)
{
    pressPos = pos;
}

void Wheel::mouseDrag(const juce::MouseEvent& e)
{
    const float h = std::max(body().getHeight(), 1.0f);
    move(pressPos - (static_cast<float>(e.getDistanceFromDragStartY()) / h));
}

void Wheel::mouseUp(const juce::MouseEvent& /*e*/)
{
    if (springs)
    {
        move(0.5f);
    }
}

std::unique_ptr<juce::AccessibilityHandler> Wheel::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<WheelValue>(*this)});
}

void Wheel::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    auto b = getLocalBounds().toFloat();
    const auto label = b.removeFromBottom(16.0f);
    const auto slot = b.reduced(2.0f, 0.0f);
    g.setColour(c.panelEdge);
    g.fillRoundedRectangle(slot, t.size.corner * 0.5f);
    const auto face = slot.reduced(3.0f);
    g.setColour(c.wheel);
    g.fillRoundedRectangle(face, t.size.corner * 0.5f);
    // Ridges that move with the wheel.
    g.setColour(c.wheelRidge);
    for (int i = 0; i < 12; ++i)
    {
        const float y = face.getY() + std::fmod((static_cast<float>(i) * 7.0f) + (pos * 40.0f), face.getHeight());
        g.drawHorizontalLine(static_cast<int>(y), face.getX() + 2.0f, face.getRight() - 2.0f);
    }
    const float y = face.getY() + (face.getHeight() * (1.0f - pos));
    g.setColour(c.accent);
    g.fillRect(juce::Rectangle<float>(face.getWidth(), 4.0f).withCentre({face.getCentreX(), y}));
    g.setColour(c.label);
    if (springs)
    {
        g.drawHorizontalLine(static_cast<int>(face.getCentreY()), slot.getX() - 2.0f, slot.getX());
    }
    g.setFont(t.captionFont());
    g.drawFittedText(t.caption(name), label.toNearestInt(), juce::Justification::centred, 1, 0.7f);
}

// ---------------------------------------------------------------------------
// Panel

Panel::Panel(const Theme& theme, juce::String title) : look(&theme), heading(std::move(title))
{
    setTitle(heading);
}

juce::Rectangle<int> Panel::content() const
{
    return getLocalBounds().withTrimmedTop(28).reduced(8, 6);
}

juce::Rectangle<int> Panel::menuArea() const
{
    return {getWidth() - 24, 2, 20, 20};
}

std::unique_ptr<juce::AccessibilityHandler> Panel::createAccessibilityHandler()
{
    if (heading.isEmpty())
    {
        return createIgnoredAccessibilityHandler(*this);
    }
    return juce::Component::createAccessibilityHandler();
}

void Panel::mouseDown(const juce::MouseEvent& e)
{
    menuPress = e.mods.isPopupMenu();
}

void Panel::mouseUp(const juce::MouseEvent& e)
{
    const bool menu = std::exchange(menuPress, false);
    if (!onMenu)
    {
        return;
    }
    const auto at = e.getPosition();
    const bool onTitle = at.y >= 0 && at.y < 24 && getLocalBounds().contains(at);
    if ((menu && onTitle) || (!menu && menuArea().contains(at)))
    {
        onMenu();
    }
}

void Panel::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    const auto b = getLocalBounds().toFloat();
    g.setColour(c.panel);
    g.fillRoundedRectangle(b, t.size.corner);
    g.setFont(t.headingFont());
    switch (t.knob)
    {
    case KnobShape::slab:
    {
        const auto bar = b.withHeight(22.0f);
        g.setColour(c.panelEdge);
        g.fillRect(bar);
        g.drawRect(b, t.size.rule);
        g.setColour(c.panel);
        g.drawText(t.caption(heading), bar.reduced(8.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
        break;
    }
    case KnobShape::cap:
    {
        g.setColour(c.panelEdge);
        g.drawRoundedRectangle(b.reduced(0.5f), t.size.corner, t.size.rule);
        g.setColour(c.heading);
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
        const auto title = b.withHeight(22.0f).reduced(10.0f, 0.0f);
        g.setColour(c.heading);
        g.drawText(t.caption(heading), title.toNearestInt(), juce::Justification::centredLeft);
        g.drawHorizontalLine(22, b.getX() + 10.0f, b.getRight() - 10.0f);
        break;
    }
    }
    if (onMenu)
    {
        // The ▼, in the title's ink.
        const auto a = menuArea().toFloat().withSizeKeepingCentre(9.0f, 5.0f);
        juce::Path arrow;
        arrow.addTriangle(a.getTopLeft(), a.getTopRight(), {a.getCentreX(), a.getBottom()});
        g.setColour(t.knob == KnobShape::slab ? c.panel : c.heading);
        g.fillPath(arrow);
    }
}

// ---------------------------------------------------------------------------
// A key

void paintKey(juce::Graphics& g, const Theme& theme, juce::Rectangle<float> area, bool black, bool held)
{
    const auto& c = theme.colour;
    if (black)
    {
        g.setColour(held ? c.keyDown : c.keyBlack);
        g.fillRect(area);
        return;
    }
    g.setColour(held ? c.keyDown : c.keyWhite);
    g.fillRect(area);
    g.setColour(c.keyBlack);
    g.drawRect(area, 1.0f);
}

// ---------------------------------------------------------------------------
// DisplayLine

DisplayLine::DisplayLine(const Theme& theme) : look(&theme)
{
    setTitle("Display");
    setSize(420, 28);
}

void DisplayLine::setLeft(juce::String text)
{
    if (text != leftText)
    {
        leftText = std::move(text);
        repaint();
    }
}

void DisplayLine::watch(const ControlTable& table, std::size_t index)
{
    watched = &table;
    watchedIndex = index;
    clearNotice();
}

void DisplayLine::notify(const juce::String& text, bool warning)
{
    noticeText = text;
    noticeWarns = warning;
    setTooltip(text);
    repaint();
}

void DisplayLine::clearNotice()
{
    if (noticeText.isEmpty())
    {
        return;
    }
    noticeText.clear();
    noticeWarns = false;
    setTooltip({});
    repaint();
}

juce::String DisplayLine::cut(const juce::String& text, const juce::Font& font, float width)
{
    if (juce::GlyphArrangement::getStringWidth(font, text) <= width)
    {
        return text;
    }
    const auto ellipsis = juce::String::fromUTF8("\xe2\x80\xa6");
    // The longest start that fits with the ellipsis: halving, then a step.
    int low = 0;
    int high = text.length();
    while (low < high)
    {
        const int mid = (low + high + 1) / 2;
        if (juce::GlyphArrangement::getStringWidth(font, text.substring(0, mid).trimEnd() + ellipsis) <= width)
        {
            low = mid;
        }
        else
        {
            high = mid - 1;
        }
    }
    return text.substring(0, low).trimEnd() + ellipsis;
}

std::unique_ptr<juce::AccessibilityHandler> DisplayLine::createAccessibilityHandler()
{
    return readOnlyTextHandler(*this, [this] { return spoken(); });
}

juce::String DisplayLine::spoken() const
{
    juce::StringArray parts{leftText};
    if (noticeText.isNotEmpty())
    {
        parts.add(noticeText);
    }
    else if (shownName.isNotEmpty())
    {
        parts.add(shownName + ": " + shownValue);
    }
    parts.removeEmptyStrings();
    return parts.joinIntoString(", ");
}

bool DisplayLine::update()
{
    if (watched == nullptr)
    {
        return false;
    }
    const auto n = watched->name(watchedIndex);
    const auto v = watched->text(watchedIndex, watched->value(watchedIndex));
    if (n == shownName && v == shownValue)
    {
        return false;
    }
    shownName = n;
    shownValue = v;
    return true;
}

void DisplayLine::paint(juce::Graphics& g)
{
    const auto& t = *look;
    const auto& c = t.colour;
    g.setColour(c.lcdBack);
    g.fillRoundedRectangle(getLocalBounds().toFloat(), t.size.corner * 0.5f);
    g.setColour(c.panelEdge);
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), t.size.corner * 0.5f, t.size.rule * 0.75f);
    g.setFont(t.lcdFont());
    auto text = getLocalBounds().reduced(10, 0);
    const auto left = text.removeFromLeft(text.getWidth() * 2 / 5);
    g.setColour(c.lcdText);
    g.drawFittedText(leftText, left, juce::Justification::centredLeft, 1, 0.8f);
    if (noticeText.isNotEmpty())
    {
        // The whole line if nothing is on the left.
        auto room = leftText.isEmpty() ? getLocalBounds().reduced(6, 0) : text;
        if (noticeWarns)
        {
            const auto mark = room.removeFromLeft(14).withSizeKeepingCentre(12, 12).toFloat();
            g.setColour(c.meterOver);
            g.fillRoundedRectangle(mark, 2.0f);
            g.setColour(c.lcdBack);
            g.drawText("!", mark, juce::Justification::centred, false);
            room.removeFromLeft(4);
        }
        g.setColour(noticeWarns ? c.meterOver : c.lcdText);
        g.drawText(cut(noticeText, t.lcdFont(), static_cast<float>(room.getWidth())), room,
                   juce::Justification::centredLeft, false);
        return;
    }
    if (shownName.isEmpty())
    {
        return;
    }
    g.setColour(c.lcdDim);
    g.drawFittedText(shownName, text.removeFromLeft(text.getWidth() * 3 / 5), juce::Justification::centredRight, 1,
                     0.8f);
    g.setColour(c.lcdText);
    g.drawFittedText(shownValue, text, juce::Justification::centredRight, 1, 0.75f);
}

} // namespace anoesis::gui
