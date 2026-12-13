// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <vector>

namespace anoesis::gui
{

/// A component showing something another thread changes (a control's value,
/// a readout). It doesn't listen for changes: the editor's tick asks it to
/// read what it shows, and repaints it only if that changed.
class LiveComponent : public juce::Component
{
public:
    /// Reads what it shows and keeps it for paint(); returns whether it
    /// changed. It doesn't repaint: the tick decides how.
    virtual bool update() = 0;
};

/// What one tick did.
struct Refreshed
{
    std::size_t changed = 0;   ///< the components whose value changed
    std::size_t repainted = 0; ///< those that repainted themselves (0 past the limit)
    juce::Rectangle<int> area; ///< past the limit, the one area of the parent repainted; else empty
};

/// The editor's tick over its live components (docs/gui/editor.md#as-built,
/// recommendation 3): every one reads its value; if no more than `eachUpTo`
/// changed, each of those repaints itself; past that, the parent repaints the
/// union of their bounds once. On macOS every repaint() re-sends every area
/// not yet drawn, so many in one tick cost their square; the union costs one
/// call but draws everything inside it.
///
/// A component that keeps its drawing in an image (setBufferedToImage) has
/// the image dropped when its value changes, so a parent's repaint draws the
/// new value. The message thread only; allocates only in add().
class Refresher
{
public:
    static constexpr std::size_t defaultEachUpTo = 16;

    explicit Refresher(juce::Component& parent, std::size_t eachUpTo = defaultEachUpTo);

    /// A component to refresh: the parent or one of its descendants, alive
    /// as long as this is.
    void add(LiveComponent& c);
    [[nodiscard]] std::size_t size() const noexcept
    {
        return components.size();
    }
    /// One tick.
    Refreshed tick();

private:
    juce::Component* parent;
    std::size_t limit;
    std::vector<LiveComponent*> components;
    std::vector<LiveComponent*> changed; ///< this tick's, up to the limit
};

} // namespace anoesis::gui
