// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include "../refresh/refresher.hpp"
#include "../theme/theme.hpp"
#include "control_table.hpp"
#include "interaction.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace anoesis::gui
{

/// What every control shares (docs/gui/design.md#as-built): one control of a
/// table, a theme, the interaction (Gesturer), keyboard focus and its ring,
/// and the handler a screen reader reads. It shows the value its last
/// update() read. The table and the theme must outlive it.
class Control : public LiveComponent
{
public:
    /// What it is to a screen reader, and how its press acts.
    enum class Role : std::uint8_t
    {
        knob,
        fader,
        stepper,
        toggle,
        menu,
        selector, ///< a few entries side by side, one chosen by a click
    };
    /// How much of it is drawn (M1.11 task 4, docs/gui/layout.md#as-built):
    /// full, with its caption and value; compact, its working part alone (a
    /// knob's dial, a menu's box) filling its bounds, for a modulation slot.
    enum class Form : std::uint8_t
    {
        full,
        compact,
    };

    Control(ControlTable& table, std::size_t index, const Theme& theme, const Interaction& settings, Role role);

    bool update() override;
    /// The value it shows.
    [[nodiscard]] float shown() const noexcept
    {
        return shownValue;
    }
    [[nodiscard]] Gesturer& gestures() noexcept
    {
        return gesturer;
    }
    [[nodiscard]] ControlTable& table() const noexcept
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
    /// The short caption a panel shows; the table's name until a layout sets
    /// one. A screen reader reads the table's name (the title) whatever it is.
    [[nodiscard]] const juce::String& caption() const noexcept
    {
        return shortName;
    }
    void setCaption(juce::String text);
    [[nodiscard]] Form form() const noexcept
    {
        return drawn;
    }
    void setForm(Form f);
    /// Drawn as focused whatever the window says (an image of the ring).
    void showFocus(bool on);
    /// A locked control's mark (M1.11 task 5, docs/gui/browser.md#as-built):
    /// a padlock at its top right in the ink colour, the value left
    /// readable. True if it changed (and repainted).
    bool setLocked(bool on);
    [[nodiscard]] bool locked() const noexcept
    {
        return lockShown;
    }
    /// An armed MIDI learn's dashed ring, in the warning colour. True if it
    /// changed (and repainted).
    bool setLearning(bool on);
    [[nodiscard]] bool learning() const noexcept
    {
        return learnShown;
    }
    /// The marks, over whatever the control drew.
    void paintOverChildren(juce::Graphics& g) override;

    /// A click that changed nothing: show the value (the LCD, M1.11 task 4).
    std::function<void(Control&)> onShowValue;
    /// Every press, before anything it changes: the control touched (the
    /// display line, M1.11 task 4).
    std::function<void(Control&)> onTouch;
    /// A menu click: a right-click, or Ctrl-click on macOS (M1.11 task 5).
    std::function<void(Control&)> onMenu;

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    bool keyPressed(const juce::KeyPress& k) override;
    void focusGained(FocusChangeType cause) override;
    void focusLost(FocusChangeType cause) override;

    /// The handler a screen reader reads: the table's name, its text, its
    /// steps, and a value or text set in one gesture. JUCE's
    /// getAccessibilityHandler() gives none to a component with no window,
    /// so a headless test calls this.
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    /// What a screen reader's press does: a toggle flips, a menu opens; the
    /// others nothing. A click that changed nothing does it too.
    virtual void activate();

protected:
    /// A click that changed nothing, after its gesture closed: activate()
    /// for a toggle and a menu, else onShowValue.
    virtual void clicked(const juce::MouseEvent& e);
    /// The point an Alt drag turns around.
    [[nodiscard]] virtual juce::Point<float> centre() const;

    [[nodiscard]] bool focused() const noexcept
    {
        return focusShown;
    }
    void paintFocus(juce::Graphics& g, juce::Rectangle<float> around) const;
    /// The caption, centred in an area, as the theme sets it.
    void drawCaption(juce::Graphics& g, juce::Rectangle<float> area) const;
    /// The table's text for the shown value, centred in an area.
    void drawValue(juce::Graphics& g, juce::Rectangle<float> area) const;

private:
    float shownValue;
    ControlTable* rows;
    std::size_t control;
    const Theme* look;
    Role kind;
    Gesturer gesturer;
    juce::String shortName;
    Form drawn = Form::full;
    bool focusShown = false;
    bool lockShown = false;
    bool learnShown = false;
};

/// A padlock at the top right of `bounds`, 8 x 10, in the theme's ink
/// colour (14.9:1 on Drafting's panel; docs/gui/browser.md, table 6).
void paintPadlock(juce::Graphics& g, juce::Rectangle<float> bounds, const Theme& theme);
/// A dashed ring inside `bounds`, in the theme's warning colour: an armed
/// MIDI learn.
void paintLearnRing(juce::Graphics& g, juce::Rectangle<float> bounds, const Theme& theme);

} // namespace anoesis::gui
