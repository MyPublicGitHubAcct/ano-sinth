// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../controls/control_table.hpp"
#include "../refresh/refresher.hpp"
#include "../theme/theme.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace anoesis::gui
{

/// The LCD (docs/gui/design.md#as-built): a title with its page's on box, a
/// page of name and value lines, one of them selected, and a footer line.
/// What it shows is set from outside (M1.11 task 4).
class LcdPanel final : public juce::Component
{
public:
    struct Line
    {
        juce::String name;
        juce::String value;
    };
    struct Page
    {
        juce::String title;
        std::vector<Line> lines;
        int selected = -1; ///< none
        bool enabled = false;
        juce::String footer;
    };

    explicit LcdPanel(const Theme& theme);
    /// Shows a page, repainting only if it differs from the one shown.
    void show(Page page);
    [[nodiscard]] const Page& shown() const noexcept
    {
        return current;
    }
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    Page current;
};

/// The display line (M1.11 task 4, docs/gui/layout.md#as-built): the
/// program on the left; the control last touched, its full name and its
/// value, on the right, read from its table at each update(). The table
/// must outlive the watch.
class DisplayLine final : public LiveComponent
{
public:
    explicit DisplayLine(const Theme& theme);

    void setLeft(juce::String text);
    [[nodiscard]] const juce::String& left() const noexcept
    {
        return leftText;
    }
    /// Shows control `index` of `table` from the next update().
    void watch(const ControlTable& table, std::size_t index);
    /// Reads the watched control's name and value; true if either changed.
    bool update() override;
    [[nodiscard]] const juce::String& name() const noexcept
    {
        return shownName;
    }
    [[nodiscard]] const juce::String& value() const noexcept
    {
        return shownValue;
    }
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    juce::String leftText;
    const ControlTable* watched = nullptr;
    std::size_t watchedIndex = 0;
    juce::String shownName;
    juce::String shownValue;
};

/// Two levels (0-1 linear, shown from -60 to +6 dB) and their over lamps.
class Meter final : public juce::Component
{
public:
    struct Levels
    {
        float left = 0.0f;
        float right = 0.0f;
        bool overLeft = false;
        bool overRight = false;
    };

    explicit Meter(const Theme& theme);
    /// Sets the levels; true if they differ from the ones shown. The caller
    /// repaints (a LiveComponent's tick, docs/gui/editor.md#as-built).
    bool show(const Levels& levels);
    [[nodiscard]] const Levels& shown() const noexcept
    {
        return current;
    }
    void paint(juce::Graphics& g) override;

private:
    const Theme* look;
    Levels current;
};

/// A pitch or mod wheel: a position 0-1 set by a vertical drag over its
/// height; a centred wheel (pitch) springs back to ½ on release. Each change
/// is reported through onMove. A screen reader reads it as a slider.
class Wheel final : public juce::Component
{
public:
    Wheel(const Theme& theme, juce::String caption, bool centred);

    [[nodiscard]] float position() const noexcept
    {
        return pos;
    }
    /// Sets the position (clamped) without reporting it.
    void setPosition(float p);
    std::function<void(float)> onMove;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    /// Sets and reports the position, if it changed.
    void move(float p);

private:
    [[nodiscard]] juce::Rectangle<float> body() const;

    const Theme* look;
    juce::String name;
    bool springs;
    float pos;
    float pressPos = 0.0f;
};

/// A titled panel's frame; its controls are its siblings or children.
class Panel final : public juce::Component
{
public:
    Panel(const Theme& theme, juce::String title);
    void paint(juce::Graphics& g) override;
    /// The area inside the frame, below the title.
    [[nodiscard]] juce::Rectangle<int> content() const;

private:
    const Theme* look;
    juce::String heading;
};

/// One key of a keyboard in the theme's colours, held or not: for a keyboard
/// component's own drawing (JUCE's MidiKeyboardComponent, in a plugin).
void paintKey(juce::Graphics& g, const Theme& theme, juce::Rectangle<float> area, bool black, bool held);

} // namespace anoesis::gui
