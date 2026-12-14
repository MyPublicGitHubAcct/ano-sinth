// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "headless.hpp"

#include <algorithm>
#include <cmath>

namespace anoesis::gui::headless
{

juce::Image render(juce::Component& c, float scale)
{
    const int w = juce::roundToInt(static_cast<float>(c.getWidth()) * scale);
    const int h = juce::roundToInt(static_cast<float>(c.getHeight()) * scale);
    juce::Image image(juce::Image::ARGB, std::max(w, 1), std::max(h, 1), true, juce::SoftwareImageType());
    juce::Graphics g(image);
    g.addTransform(juce::AffineTransform::scale(scale));
    c.paintEntireComponent(g, false);
    return image;
}

juce::Colour colourAt(const juce::Image& image, juce::Point<float> at, float scale)
{
    const int x = juce::jlimit(0, image.getWidth() - 1, static_cast<int>(std::floor(at.x * scale)));
    const int y = juce::jlimit(0, image.getHeight() - 1, static_cast<int>(std::floor(at.y * scale)));
    return image.getPixelAt(x, y);
}

std::size_t differingPixels(const juce::Image& a, const juce::Image& b)
{
    if (a.getBounds() != b.getBounds())
    {
        return static_cast<std::size_t>(std::max(a.getWidth() * a.getHeight(), b.getWidth() * b.getHeight()));
    }
    const juce::Image::BitmapData da(a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData db(b, juce::Image::BitmapData::readOnly);
    std::size_t n = 0;
    for (int y = 0; y < a.getHeight(); ++y)
    {
        for (int x = 0; x < a.getWidth(); ++x)
        {
            if (da.getPixelColour(x, y) != db.getPixelColour(x, y))
            {
                ++n;
            }
        }
    }
    return n;
}

namespace
{

juce::MouseEvent mouseEvent(juce::Component& c, juce::Point<float> at, juce::ModifierKeys mods, juce::Point<float> down,
                            int clicks, bool dragged)
{
    const auto now = juce::Time::getCurrentTime();
    return {juce::Desktop::getInstance().getMainMouseSource(),
            at,
            mods,
            juce::MouseInputSource::defaultPressure,
            juce::MouseInputSource::defaultOrientation,
            juce::MouseInputSource::defaultRotation,
            juce::MouseInputSource::defaultTiltX,
            juce::MouseInputSource::defaultTiltY,
            &c,
            &c,
            now,
            down,
            now,
            clicks,
            dragged};
}

} // namespace

void dragBy(juce::Component& c, juce::Point<float> from, float dy, int moves, juce::ModifierKeys mods)
{
    const auto held = mods.withFlags(juce::ModifierKeys::leftButtonModifier);
    c.mouseDown(mouseEvent(c, from, held, from, 1, false));
    for (int m = 1; m <= moves; ++m)
    {
        const float y = from.y + (dy * static_cast<float>(m) / static_cast<float>(moves));
        c.mouseDrag(mouseEvent(c, {from.x, y}, held, from, 1, true));
    }
    c.mouseUp(mouseEvent(c, {from.x, from.y + dy}, mods, from, 1, moves > 0));
}

void click(juce::Component& c, juce::Point<float> at, juce::ModifierKeys mods)
{
    const auto held = mods.isAnyMouseButtonDown() ? mods : mods.withFlags(juce::ModifierKeys::leftButtonModifier);
    c.mouseDown(mouseEvent(c, at, held, at, 1, false));
    c.mouseUp(mouseEvent(c, at, mods.withoutMouseButtons(), at, 1, false));
}

void wheel(juce::Component& c, juce::Point<float> at, const juce::MouseWheelDetails& details)
{
    c.mouseWheelMove(mouseEvent(c, at, {}, at, 0, false), details);
}

void doubleClick(juce::Component& c, juce::Point<float> at)
{
    const auto held = juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier);
    const juce::ModifierKeys none;
    c.mouseDown(mouseEvent(c, at, held, at, 1, false));
    c.mouseUp(mouseEvent(c, at, none, at, 1, false));
    c.mouseDown(mouseEvent(c, at, held, at, 2, false));
    c.mouseUp(mouseEvent(c, at, none, at, 2, false));
    c.mouseDoubleClick(mouseEvent(c, at, none, at, 2, false));
}

void ScriptedAsker::openFiles(const juce::String& title, const juce::String& pattern, bool /*several*/, Files done)
{
    asked.add(title);
    patterns.add(pattern);
    done(files);
}

void ScriptedAsker::saveFile(const juce::String& title, const juce::String& pattern, const juce::File& /*suggested*/,
                             OneFile done)
{
    asked.add(title);
    patterns.add(pattern);
    done(file);
}

void ScriptedAsker::chooseFolder(const juce::String& title, const juce::File& /*start*/, OneFile done)
{
    asked.add(title);
    patterns.add({});
    done(file);
}

} // namespace anoesis::gui::headless
