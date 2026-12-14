// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../files/asker.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>

/// The headless harness (docs/gui/editor.md#as-built, recommendation 9): a
/// component drawn into an image and driven by mouse events built by hand,
/// with no window, so a console test runner can test it on every platform.
/// Drawn with JUCE's software renderer, the same code everywhere; images are
/// checked by what they contain, not by hash (each platform's renderer
/// anti-aliases differently).
namespace anoesis::gui::headless
{

/// The component and its children drawn into an image at a scale (2: a
/// Retina display) with the software renderer. Each pixel of the component
/// is `scale` pixels of the image.
[[nodiscard]] juce::Image render(juce::Component& c, float scale = 1.0f);

/// The colour of the image at a point of the component it was rendered from.
[[nodiscard]] juce::Colour colourAt(const juce::Image& image, juce::Point<float> at, float scale = 1.0f);

/// The pixels in which two images of one size differ (every pixel if their
/// sizes differ).
[[nodiscard]] std::size_t differingPixels(const juce::Image& a, const juce::Image& b);

/// A whole drag through the component's mouse calls, as a mouse sends them: a
/// press at `from`, `moves` steps to `from` + (0, dy), a release; `mods`
/// (Shift, Alt) held throughout.
void dragBy(juce::Component& c, juce::Point<float> from, float dy, int moves = 8, juce::ModifierKeys mods = {});

/// A click at a point: a press and a release, `mods` held (a button in it,
/// such as the right button, replaces the left).
void click(juce::Component& c, juce::Point<float> at, juce::ModifierKeys mods = {});

/// A wheel's move over the component at a point.
void wheel(juce::Component& c, juce::Point<float> at, const juce::MouseWheelDetails& details);

/// A double-click at a point: two presses and releases, the second with two
/// clicks, then the double-click call.
void doubleClick(juce::Component& c, juce::Point<float> at);

/// A test's answers to an editor's file questions (M1.11 task 5), given at
/// once, with what was asked.
class ScriptedAsker final : public Asker
{
public:
    juce::Array<juce::File> files; ///< openFiles()'s answer
    juce::File file;               ///< saveFile()'s and chooseFolder()'s
    juce::StringArray asked;       ///< the titles, in order
    juce::StringArray patterns;    ///< the patterns, in order ("" for a folder)

    void openFiles(const juce::String& title, const juce::String& pattern, bool several, Files done) override;
    void saveFile(const juce::String& title, const juce::String& pattern, const juce::File& suggested,
                  OneFile done) override;
    void chooseFolder(const juce::String& title, const juce::File& start, OneFile done) override;
};

} // namespace anoesis::gui::headless
