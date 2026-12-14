// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

// M1.11 task 3, stage 1 (docs/gui/resizing.md): how an editor scales, on a
// toy design of libs/gui's own components that knows nothing about Brutalis.
// Every candidate is a setting:
// - Scaling: one fixed design under a transform, or laid out afresh at each
//   scale (every bound and the theme's sizes multiplied by it);
// - Sizing: free, a fixed aspect, or steps (100 %, 125 %, ...);
// - the limits.

#include "toy_table.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace anoesis::test::gui_resize
{

/// How the design meets a size.
enum class Scaling : std::uint8_t
{
    transform, ///< laid out once at 100 %, drawn under AffineTransform::scale
    reflow,    ///< every bound and the theme's sizes multiplied by the scale
};

/// What sizes a drag on a corner or a host's window may give.
enum class Sizing : std::uint8_t
{
    free,   ///< any width and height in the limits; the design fits inside
    aspect, ///< any scale in the limits, the design's aspect kept
    steps,  ///< the nearest of a list of scales
};

/// The scales a size may take.
struct ScaleLimits
{
    float minimum = 0.75f;
    float maximum = 2.0f;
    std::vector<float> steps{0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f};
};

/// The largest scale at which a design fits an area.
[[nodiscard]] float fitScale(juce::Point<int> design, juce::Rectangle<int> area) noexcept;
/// The step nearest a scale (the first of two as near).
[[nodiscard]] float nearestStep(float scale, const std::vector<float>& steps) noexcept;
/// A design's size at a scale, each side rounded.
[[nodiscard]] juce::Point<int> sizeAt(juce::Point<int> design, float scale) noexcept;
/// A rectangle of the design at a scale, its edges rounded, so that two
/// rectangles that touch at 100 % touch at every scale.
[[nodiscard]] juce::Rectangle<int> scaled(juce::Rectangle<int> r, float scale) noexcept;
/// A theme's sizes (corner, rule, arc, the four text heights) times a scale.
[[nodiscard]] gui::Theme scaledTheme(const gui::Theme& base, float scale);

/// The constrainer an editor gives its host and its corner: the limits as
/// sizes, the aspect fixed for `aspect` and `steps`, and a size snapped to
/// the nearest step for `steps` (in checkBounds(), which only a caller of
/// setBoundsForComponent() or a window's peer runs).
class ScaleConstrainer final : public juce::ComponentBoundsConstrainer
{
public:
    ScaleConstrainer(juce::Point<int> design, Sizing sizing, ScaleLimits limits);

    void checkBounds(juce::Rectangle<int>& bounds, const juce::Rectangle<int>& previous,
                     const juce::Rectangle<int>& limits, bool stretchingTop, bool stretchingLeft, bool stretchingBottom,
                     bool stretchingRight) override;

    [[nodiscard]] Sizing sizing() const noexcept
    {
        return kind;
    }
    [[nodiscard]] const ScaleLimits& limits() const noexcept
    {
        return range;
    }

private:
    juce::Point<int> designSize;
    Sizing kind;
    ScaleLimits range;
};

/// A toy editor of libs/gui's components on the toy table: an oscillator
/// panel (two knobs, a stepper, a menu, a switch), a filter panel (a menu, a
/// fader, a knob), the LCD, the meter and a wheel. Laid out at a scale: each
/// child at its 100 % rectangle times the scale, the theme's sizes too.
class ToyDesign final : public juce::Component
{
public:
    static constexpr int width = 560;
    static constexpr int height = 260;

    ToyDesign(gui_toy::ToyRows& rows, const gui::Theme& theme);
    ToyDesign(const ToyDesign&) = delete;
    ToyDesign& operator=(const ToyDesign&) = delete;
    ToyDesign(ToyDesign&&) = delete;
    ToyDesign& operator=(ToyDesign&&) = delete;
    ~ToyDesign() override;

    /// Every child at its rectangle times the scale, and the theme's sizes.
    void layOut(float scale);
    [[nodiscard]] float laidOutAt() const noexcept
    {
        return layoutScale;
    }

    /// The live controls, and the volume knob.
    [[nodiscard]] const std::vector<gui::Control*>& controls() const noexcept
    {
        return live;
    }
    [[nodiscard]] gui::Knob& volumeKnob() const noexcept
    {
        return *volume;
    }
    /// The theme the children draw with (scaled for a reflow).
    [[nodiscard]] const gui::Theme& theme() const noexcept
    {
        return current;
    }

    void paint(juce::Graphics& g) override;

private:
    struct Placed
    {
        juce::Component* component;
        juce::Rectangle<int> at; ///< at 100 %
    };
    template <typename T, typename... Args>
    T& add(juce::Rectangle<int> at, Args&&... args);
    template <typename T>
    T& addControl(juce::Rectangle<int> at, gui_toy::ToyRows& rows, std::size_t index, const gui::Interaction& settings);

    gui::Theme base;
    gui::Theme current; ///< every child holds it
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<Placed> placed;
    std::vector<gui::Control*> live;
    gui::Knob* volume = nullptr;
    float layoutScale = 1.0f;
};

/// An editor that holds the toy design and meets any size it is given: the
/// largest scale at which the design fits (the size's own for `aspect` and
/// `steps`), the design centred, the bands left over drawn as the background.
class ResizableFrame final : public juce::Component
{
public:
    ResizableFrame(gui_toy::ToyRows& rows, const gui::Theme& theme, Scaling scaling, Sizing sizing,
                   ScaleLimits limits = {});

    /// Sizes the frame to the design at a scale, through the constrainer (a
    /// size menu's choice, or a size the session restores).
    void setScale(float scale);
    [[nodiscard]] float scale() const noexcept
    {
        return current;
    }
    [[nodiscard]] Scaling scaling() const noexcept
    {
        return mode;
    }
    [[nodiscard]] ToyDesign& design() noexcept
    {
        return content;
    }
    [[nodiscard]] ScaleConstrainer& constrainer() noexcept
    {
        return sizes;
    }
    /// The area the design covers, in the frame's coordinates.
    [[nodiscard]] juce::Rectangle<float> designArea() const;
    /// The share of the frame the design doesn't cover (0 when it fits).
    [[nodiscard]] double unusedShare() const;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    Scaling mode;
    ScaleConstrainer sizes;
    ToyDesign content;
    float current = 1.0f;
};

} // namespace anoesis::test::gui_resize
