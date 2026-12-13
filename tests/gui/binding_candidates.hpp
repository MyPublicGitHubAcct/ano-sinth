// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 1, stage 1 (docs/gui/editor.md): how a control in libs/gui is
// bound to the value it shows and edits, how the editor refreshes it, and the
// headless harness that drives and draws components in a console runner. On
// a toy model of its own, so nothing here knows Brutalis.
//
// Three bindings, each a type a control is templated on so that the knob's
// code is the same for all three:
//   - PerControl: one ControlModel object per control (a virtual interface);
//   - Indexed: one ControlTable for many controls, each holding its index;
//   - Closures: a struct of std::functions per control.
// The knob is a placeholder (task 2 designs the real one): a vertical drag,
// a double-click reset, and a drawing about as costly as a real knob's.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace anoesis::test::gui_binding
{

/// What the editor did to a row, in order.
struct Gesture
{
    enum class Kind : std::uint8_t
    {
        begin,
        set,
        end,
    };
    Kind kind = Kind::begin;
    std::size_t row = 0;
    float value = 0.0f;
};

/// The toy model: rows a host or the audio thread may set at any moment, one
/// atomic each (as the plugin's parameters are), with a default, a step count
/// (every fifth row has 5 steps; the rest are continuous), a text, and a log
/// of the gestures the editor sends.
class ToyRows
{
public:
    explicit ToyRows(std::size_t count);

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] float value(std::size_t row) const noexcept;
    /// A host's or the audio thread's change; any thread.
    void setFromHost(std::size_t row, float v) noexcept;
    [[nodiscard]] float defaultValue(std::size_t row) const noexcept;
    [[nodiscard]] int steps(std::size_t row) const noexcept;
    [[nodiscard]] std::string text(std::size_t row, float v) const;

    void begin(std::size_t row);
    void set(std::size_t row, float v);
    void end(std::size_t row);
    [[nodiscard]] std::vector<Gesture> gestures() const;
    void clearGestures();

private:
    std::vector<std::atomic<float>> values;
    mutable std::mutex logLock;
    std::vector<Gesture> log;
};

// ---------------------------------------------------------------------------
// The three bindings

/// PerControl: what one control sees of its value.
class ControlModel
{
public:
    ControlModel() = default;
    ControlModel(const ControlModel&) = delete;
    ControlModel& operator=(const ControlModel&) = delete;
    ControlModel(ControlModel&&) = delete;
    ControlModel& operator=(ControlModel&&) = delete;
    virtual ~ControlModel() = default;

    [[nodiscard]] virtual float value() const noexcept = 0;
    [[nodiscard]] virtual float defaultValue() const noexcept = 0;
    [[nodiscard]] virtual int steps() const noexcept = 0;
    [[nodiscard]] virtual std::string text(float v) const = 0;
    virtual void begin() = 0;
    virtual void set(float v) = 0;
    virtual void end() = 0;
};

/// Indexed: what many controls see, each by its index.
class ControlTable
{
public:
    ControlTable() = default;
    ControlTable(const ControlTable&) = delete;
    ControlTable& operator=(const ControlTable&) = delete;
    ControlTable(ControlTable&&) = delete;
    ControlTable& operator=(ControlTable&&) = delete;
    virtual ~ControlTable() = default;

    [[nodiscard]] virtual std::size_t size() const noexcept = 0;
    [[nodiscard]] virtual float value(std::size_t i) const noexcept = 0;
    /// Every value at once, for a refresh that reads them in one call.
    virtual void values(std::span<float> out) const noexcept = 0;
    [[nodiscard]] virtual float defaultValue(std::size_t i) const noexcept = 0;
    [[nodiscard]] virtual int steps(std::size_t i) const noexcept = 0;
    [[nodiscard]] virtual std::string text(std::size_t i, float v) const = 0;
    virtual void begin(std::size_t i) = 0;
    virtual void set(std::size_t i, float v) = 0;
    virtual void end(std::size_t i) = 0;
};

/// Closures: what one control sees, as functions.
struct ControlFunctions
{
    std::function<float()> value;
    std::function<float()> defaultValue;
    std::function<int()> steps;
    std::function<std::string(float)> text;
    std::function<void()> begin;
    std::function<void(float)> set;
    std::function<void()> end;
};

/// The handle a knob holds, one per binding; each gives the knob the same
/// seven calls.
struct PerControl
{
    ControlModel* model = nullptr;
    [[nodiscard]] float value() const noexcept
    {
        return model->value();
    }
    [[nodiscard]] float defaultValue() const noexcept
    {
        return model->defaultValue();
    }
    [[nodiscard]] int steps() const noexcept
    {
        return model->steps();
    }
    [[nodiscard]] std::string text(float v) const
    {
        return model->text(v);
    }
    void begin() const
    {
        model->begin();
    }
    void set(float v) const
    {
        model->set(v);
    }
    void end() const
    {
        model->end();
    }
};

struct Indexed
{
    ControlTable* table = nullptr;
    std::size_t index = 0;
    [[nodiscard]] float value() const noexcept
    {
        return table->value(index);
    }
    [[nodiscard]] float defaultValue() const noexcept
    {
        return table->defaultValue(index);
    }
    [[nodiscard]] int steps() const noexcept
    {
        return table->steps(index);
    }
    [[nodiscard]] std::string text(float v) const
    {
        return table->text(index, v);
    }
    void begin() const
    {
        table->begin(index);
    }
    void set(float v) const
    {
        table->set(index, v);
    }
    void end() const
    {
        table->end(index);
    }
};

struct Closures
{
    const ControlFunctions* functions = nullptr;
    [[nodiscard]] float value() const
    {
        return functions->value();
    }
    [[nodiscard]] float defaultValue() const
    {
        return functions->defaultValue();
    }
    [[nodiscard]] int steps() const
    {
        return functions->steps();
    }
    [[nodiscard]] std::string text(float v) const
    {
        return functions->text(v);
    }
    void begin() const
    {
        functions->begin();
    }
    void set(float v) const
    {
        functions->set(v);
    }
    void end() const
    {
        functions->end();
    }
};

/// The toy rows as each binding: one ControlModel per row, one ControlTable,
/// or one ControlFunctions per row. Built once; the handles point into it.
class ToyBindings
{
public:
    explicit ToyBindings(ToyRows& rows);
    ToyBindings(const ToyBindings&) = delete;
    ToyBindings& operator=(const ToyBindings&) = delete;
    ToyBindings(ToyBindings&&) = delete;
    ToyBindings& operator=(ToyBindings&&) = delete;
    ~ToyBindings();

    [[nodiscard]] PerControl perControl(std::size_t row) const;
    [[nodiscard]] Indexed indexed(std::size_t row) const;
    [[nodiscard]] Closures closures(std::size_t row) const;
    [[nodiscard]] ControlTable& table() const;

private:
    struct Parts;
    std::unique_ptr<Parts> parts;
};

// ---------------------------------------------------------------------------
// The knob and the refresh

/// How the placeholder knob answers a drag: the pixels for the whole range
/// (task 2 decides the real figure).
inline constexpr float dragPixels = 200.0f;

/// A placeholder knob on a binding: an arc, a pointer and its value's text,
/// about what a real knob draws. It shows the value it last read in
/// refresh(); a vertical drag opens a gesture on the press, sets values as it
/// moves, and closes it on the release; a double-click sets the default in a
/// gesture of its own.
template <typename B>
class Knob final : public juce::Component
{
public:
    explicit Knob(B binding);

    /// The editor's tick: read the value, and repaint if it isn't the one
    /// shown. Returns whether it changed.
    bool refresh();
    /// The same without the repaint, for a tick that repaints for many
    /// knobs at once. Returns whether it changed.
    bool update();
    /// Repaints the knob (and counts it in repaints()).
    void repaintShown();
    [[nodiscard]] float shown() const noexcept
    {
        return shownValue;
    }
    [[nodiscard]] std::size_t repaints() const noexcept
    {
        return repaintCount;
    }
    /// The times paint() ran (a window's paints, or a render's).
    [[nodiscard]] std::size_t paints() const noexcept
    {
        return paintCount;
    }

    // Defined in binding_candidates.cpp and instantiated there for every
    // binding (the extern templates below), which this check doesn't see.
    // NOLINTBEGIN(portability-template-virtual-member-function)
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    // NOLINTEND(portability-template-virtual-member-function)

private:
    B binding;
    float shownValue = 0.0f;
    float pressValue = 0.0f;
    bool dragging = false;
    std::size_t repaintCount = 0;
    std::size_t paintCount = 0;
};

/// The editor's tick over a set of knobs: each reads its value and repaints if
/// it changed; with onlyShowing, a knob not showing (a hidden page) isn't
/// read. Returns the knobs that changed.
template <typename K>
std::size_t tick(std::span<K* const> knobs, bool onlyShowing)
{
    std::size_t changed = 0;
    for (K* k : knobs)
    {
        if (onlyShowing && !k->isShowing())
        {
            continue;
        }
        if (k->refresh())
        {
            ++changed;
        }
    }
    return changed;
}

// Instantiated once, in binding_candidates.cpp, for the three bindings.
extern template class Knob<PerControl>;
extern template class Knob<Indexed>;
extern template class Knob<Closures>;

/// What a gathered tick did: the knobs that changed, and the one area of
/// their parent it repainted (empty if none, or if each repainted itself).
struct Gathered
{
    std::size_t changed = 0;
    juce::Rectangle<int> area;
};

/// The editor's tick, gathered: each knob reads its value without repainting;
/// then, if no more than eachUpTo changed, each of those repaints itself, and
/// otherwise the parent repaints the union of their bounds once. On macOS
/// each repaint() re-sends every area not yet drawn to the view
/// (NSViewComponentPeer::setNeedsDisplayRectangles), so n repaints in one
/// tick cost about n²/2 calls; the union costs one, but draws every knob
/// inside it, changed or not. The knobs are the parent's children.
template <typename K>
Gathered tickGathered(std::span<K* const> knobs, bool onlyShowing, juce::Component& parent, std::size_t eachUpTo = 0)
{
    Gathered out;
    std::vector<K*> changed;
    changed.reserve(eachUpTo + 1);
    for (K* k : knobs)
    {
        if (onlyShowing && !k->isShowing())
        {
            continue;
        }
        if (k->update())
        {
            ++out.changed;
            out.area = out.area.getUnion(k->getBoundsInParent());
            if (changed.size() <= eachUpTo)
            {
                changed.push_back(k);
            }
        }
    }
    if (out.changed <= eachUpTo)
    {
        for (K* k : changed)
        {
            k->repaintShown();
        }
        out.area = {};
    }
    else
    {
        parent.repaint(out.area);
    }
    return out;
}

// ---------------------------------------------------------------------------
// The headless harness

/// A component drawn into an image at a scale (2 is a Retina display), with
/// the platform's renderer (CoreGraphics on macOS, Direct2D on Windows) or
/// JUCE's own software renderer, which is the same code everywhere.
enum class Renderer : std::uint8_t
{
    native,
    software,
};
[[nodiscard]] juce::Image render(juce::Component& c, float scale, Renderer r);

/// A whole drag through the component's mouse calls, as a real mouse would
/// send them: a press at `from`, `moves` steps to `from` + (0, dy), a release.
/// With modifiers (Shift, Alt) held throughout.
void dragBy(juce::Component& c, juce::Point<float> from, float dy, int moves, juce::ModifierKeys mods);
/// A double-click at a point: two presses and releases, the second with two
/// clicks, then the double-click call.
void doubleClick(juce::Component& c, juce::Point<float> at);

/// A 64-bit hash of an image's pixels (FNV-1a over its ARGB bytes).
[[nodiscard]] std::uint64_t pixelHash(const juce::Image& image);

} // namespace anoesis::test::gui_binding
