// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

/// How an editor meets a size (docs/gui/resizing.md#as-built): one fixed
/// design, laid out once at 100 %, drawn under a zoom. A drag may give any
/// scale in a range, the design's aspect kept; a size menu offers the range's
/// steps. Nothing below the editor knows the zoom, so a drag on a control is
/// in the design's pixels. A display's density (Retina, a Windows scale, a
/// VST3 host's content scale) reaches JUCE's peer and multiplies the zoom; it
/// needs nothing here.
namespace anoesis::gui
{

/// The scales an editor may take: any from `minimum` to `maximum` for a drag
/// on its corner or a host's window, and `steps` for a size menu.
struct ScaleRange
{
    float minimum = 0.75f;
    float maximum = 2.0f;
    std::vector<float> steps{0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f};

    /// A scale in the range: one below or above it is the nearer end; one
    /// that isn't a number is 1, or the nearer end if 1 isn't in the range.
    [[nodiscard]] float clamp(float scale) const noexcept;
};

/// The largest scale at which a design fits an area (1 for an empty design).
[[nodiscard]] float fitScale(juce::Point<int> design, juce::Rectangle<int> area) noexcept;
/// A design's size at a scale, each side rounded.
[[nodiscard]] juce::Point<int> sizeAt(juce::Point<int> design, float scale) noexcept;
/// A scale as a size menu shows it: "125 %".
[[nodiscard]] juce::String scaleText(float scale);

/// The constrainer an editor gives its host and its corner: the design's size
/// at the range's ends as the limits, and the design's aspect fixed. (JUCE's
/// VST3 wrapper reads only these from it to answer a host.)
class ScaleConstrainer final : public juce::ComponentBoundsConstrainer
{
public:
    explicit ScaleConstrainer(ScaleRange range = {});

    /// The design's size at 100 %: the limits and the aspect follow it.
    void setDesign(juce::Point<int> design);
    [[nodiscard]] juce::Point<int> design() const noexcept
    {
        return designSize;
    }
    [[nodiscard]] const ScaleRange& range() const noexcept
    {
        return scales;
    }

private:
    ScaleRange scales;
    juce::Point<int> designSize;
};

/// One fixed design under a zoom: the design, the editor's child (JUCE
/// asserts if an editor transforms itself), keeps its size at 100 % and is
/// drawn under AffineTransform::scale, centred in the editor. The editor
/// calls fit() from its resized(), and sizes itself by choose() for a scale a
/// menu or a session gives. The design must outlive it.
class Zoom
{
public:
    explicit Zoom(juce::Component& design, ScaleRange range = {});

    /// The design's size at 100 % (a keyboard shown or hidden changes it):
    /// the design is laid out at it, and the constrainer follows.
    void setDesignSize(juce::Point<int> size);
    [[nodiscard]] juce::Point<int> designSize() const noexcept
    {
        return sizes.design();
    }

    /// The editor's size for a scale (in the range), which fit() then meets
    /// with exactly that scale.
    [[nodiscard]] juce::Point<int> choose(float scale);
    /// The design fitted to the editor's area: the chosen scale if the area
    /// is its size, else the largest in the range at which the design fits;
    /// the design centred. Returns the scale.
    float fit(juce::Rectangle<int> area);
    /// The scale the last fit() gave (1 before one).
    [[nodiscard]] float scale() const noexcept
    {
        return current;
    }

    [[nodiscard]] ScaleConstrainer& constrainer() noexcept
    {
        return sizes;
    }
    [[nodiscard]] const ScaleRange& range() const noexcept
    {
        return sizes.range();
    }

private:
    juce::Component* content;
    ScaleConstrainer sizes;
    float chosen = 1.0f;
    float current = 1.0f;
};

/// A size menu: an item per step ("75 %", ...), the step at `current`
/// ticked, then "Set as default". Each item calls its function.
[[nodiscard]] juce::PopupMenu sizeMenu(const ScaleRange& range, float current, const std::function<void(float)>& choose,
                                       const std::function<void()>& setDefault);

} // namespace anoesis::gui
