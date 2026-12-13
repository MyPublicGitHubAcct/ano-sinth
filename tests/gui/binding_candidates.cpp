// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "binding_candidates.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iomanip>
#include <memory>
#include <numbers>
#include <sstream>
#include <utility>

namespace anoesis::test::gui_binding
{

// ---------------------------------------------------------------------------
// ToyRows

ToyRows::ToyRows(std::size_t count) : values(count)
{
    for (std::size_t r = 0; r < count; ++r)
    {
        values[r].store(defaultValue(r), std::memory_order_relaxed);
    }
}

std::size_t ToyRows::size() const noexcept
{
    return values.size();
}

float ToyRows::value(std::size_t row) const noexcept
{
    return values[row].load(std::memory_order_relaxed);
}

void ToyRows::setFromHost(std::size_t row, float v) noexcept
{
    values[row].store(v, std::memory_order_relaxed);
}

float ToyRows::defaultValue(std::size_t row) const noexcept
{
    // Spread over the range so neighbours differ; every row is in [0, 1].
    return static_cast<float>(row % 11) / 10.0f;
}

int ToyRows::steps(std::size_t row) const noexcept
{
    return row % 5 == 4 ? 5 : 0;
}

std::string ToyRows::text(std::size_t row, float v) const
{
    std::ostringstream s;
    if (steps(row) > 0)
    {
        s << "Step " << static_cast<int>(std::lround(v * static_cast<float>(steps(row) - 1))) + 1;
    }
    else
    {
        s << std::fixed << std::setprecision(2) << v * 10.0f;
    }
    return s.str();
}

void ToyRows::begin(std::size_t row)
{
    const std::scoped_lock l(logLock);
    log.push_back({.kind = Gesture::Kind::begin, .row = row, .value = value(row)});
}

void ToyRows::set(std::size_t row, float v)
{
    values[row].store(v, std::memory_order_relaxed);
    const std::scoped_lock l(logLock);
    log.push_back({.kind = Gesture::Kind::set, .row = row, .value = v});
}

void ToyRows::end(std::size_t row)
{
    const std::scoped_lock l(logLock);
    log.push_back({.kind = Gesture::Kind::end, .row = row, .value = value(row)});
}

std::vector<Gesture> ToyRows::gestures() const
{
    const std::scoped_lock l(logLock);
    return log;
}

void ToyRows::clearGestures()
{
    const std::scoped_lock l(logLock);
    log.clear();
}

// ---------------------------------------------------------------------------
// ToyBindings

namespace
{

class ToyModel final : public ControlModel
{
public:
    ToyModel(ToyRows& r, std::size_t i) : rows(&r), row(i) {}
    [[nodiscard]] float value() const noexcept override
    {
        return rows->value(row);
    }
    [[nodiscard]] float defaultValue() const noexcept override
    {
        return rows->defaultValue(row);
    }
    [[nodiscard]] int steps() const noexcept override
    {
        return rows->steps(row);
    }
    [[nodiscard]] std::string text(float v) const override
    {
        return rows->text(row, v);
    }
    void begin() override
    {
        rows->begin(row);
    }
    void set(float v) override
    {
        rows->set(row, v);
    }
    void end() override
    {
        rows->end(row);
    }

private:
    ToyRows* rows;
    std::size_t row;
};

class ToyTable final : public ControlTable
{
public:
    explicit ToyTable(ToyRows& r) : rows(&r) {}
    [[nodiscard]] std::size_t size() const noexcept override
    {
        return rows->size();
    }
    [[nodiscard]] float value(std::size_t i) const noexcept override
    {
        return rows->value(i);
    }
    void values(std::span<float> out) const noexcept override
    {
        const std::size_t n = std::min(out.size(), rows->size());
        for (std::size_t i = 0; i < n; ++i)
        {
            out[i] = rows->value(i);
        }
    }
    [[nodiscard]] float defaultValue(std::size_t i) const noexcept override
    {
        return rows->defaultValue(i);
    }
    [[nodiscard]] int steps(std::size_t i) const noexcept override
    {
        return rows->steps(i);
    }
    [[nodiscard]] std::string text(std::size_t i, float v) const override
    {
        return rows->text(i, v);
    }
    void begin(std::size_t i) override
    {
        rows->begin(i);
    }
    void set(std::size_t i, float v) override
    {
        rows->set(i, v);
    }
    void end(std::size_t i) override
    {
        rows->end(i);
    }

private:
    ToyRows* rows;
};

ControlFunctions functionsFor(ToyRows& rows, std::size_t row)
{
    ToyRows* r = &rows;
    return {
        .value = [r, row] { return r->value(row); },
        .defaultValue = [r, row] { return r->defaultValue(row); },
        .steps = [r, row] { return r->steps(row); },
        .text = [r, row](float v) { return r->text(row, v); },
        .begin = [r, row] { r->begin(row); },
        .set = [r, row](float v) { r->set(row, v); },
        .end = [r, row] { r->end(row); },
    };
}

} // namespace

struct ToyBindings::Parts
{
    std::vector<std::unique_ptr<ToyModel>> models;
    std::unique_ptr<ToyTable> table;
    std::vector<ControlFunctions> functions;
};

ToyBindings::ToyBindings(ToyRows& rows) : parts(std::make_unique<Parts>())
{
    parts->models.reserve(rows.size());
    parts->functions.reserve(rows.size());
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        parts->models.push_back(std::make_unique<ToyModel>(rows, r));
        parts->functions.push_back(functionsFor(rows, r));
    }
    parts->table = std::make_unique<ToyTable>(rows);
}

ToyBindings::~ToyBindings() = default;

PerControl ToyBindings::perControl(std::size_t row) const
{
    return {.model = parts->models[row].get()};
}

Indexed ToyBindings::indexed(std::size_t row) const
{
    return {.table = parts->table.get(), .index = row};
}

Closures ToyBindings::closures(std::size_t row) const
{
    return {.functions = &parts->functions[row]};
}

ControlTable& ToyBindings::table() const
{
    return *parts->table;
}

// ---------------------------------------------------------------------------
// Knob

namespace
{

/// A stepped value's nearest step; a continuous value as it is.
float snapped(float v, int steps)
{
    if (steps <= 1)
    {
        return v;
    }
    const auto last = static_cast<float>(steps - 1);
    return std::round(v * last) / last;
}

} // namespace

template <typename B>
Knob<B>::Knob(B b) : binding(b), shownValue(b.value())
{
    setSize(48, 64);
}

template <typename B>
bool Knob<B>::refresh()
{
    if (!update())
    {
        return false;
    }
    repaintShown();
    return true;
}

template <typename B>
void Knob<B>::repaintShown()
{
    ++repaintCount;
    repaint();
}

template <typename B>
bool Knob<B>::update()
{
    const float v = binding.value();
    if (std::bit_cast<std::uint32_t>(v) == std::bit_cast<std::uint32_t>(shownValue))
    {
        return false;
    }
    shownValue = v;
    // A knob that keeps its drawing in an image (setBufferedToImage) must
    // drop it here: a gathered tick repaints the parent, which copies each
    // child's image, so a kept one would show the old value. repaint() does
    // this itself.
    if (auto* cached = getCachedComponentImage(); cached != nullptr)
    {
        (void)cached->invalidateAll();
    }
    return true;
}

template <typename B>
void Knob<B>::paint(juce::Graphics& g)
{
    // About what a real knob draws: a filled body, a track arc, a value arc,
    // a pointer and a line of text.
    ++paintCount;
    constexpr float start = std::numbers::pi_v<float> * 1.25f;
    constexpr float sweep = std::numbers::pi_v<float> * 1.5f;
    const auto bounds = getLocalBounds().toFloat();
    const auto dial = bounds.withHeight(bounds.getWidth()).reduced(4.0f);
    const auto centre = dial.getCentre();
    const float radius = dial.getWidth() * 0.5f;

    g.setColour(juce::Colour(0xff202428));
    g.fillEllipse(dial);

    juce::Path track;
    track.addCentredArc(centre.x, centre.y, radius - 3.0f, radius - 3.0f, 0.0f, -start, -start + sweep, true);
    g.setColour(juce::Colour(0xff3a4048));
    g.strokePath(track, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    juce::Path arc;
    const float angle = -start + (sweep * shownValue);
    arc.addCentredArc(centre.x, centre.y, radius - 3.0f, radius - 3.0f, 0.0f, -start, angle, true);
    g.setColour(juce::Colour(0xffe0a030));
    g.strokePath(arc, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const juce::Point<float> tip(centre.x + ((radius - 8.0f) * std::sin(angle)),
                                 centre.y - ((radius - 8.0f) * std::cos(angle)));
    g.setColour(juce::Colours::white);
    g.drawLine({centre, tip}, 2.0f);

    g.setColour(juce::Colour(0xffc8ccd0));
    g.setFont(juce::FontOptions(11.0f));
    g.drawText(binding.text(shownValue), bounds.withTop(dial.getBottom() + 2.0f), juce::Justification::centredTop);
}

template <typename B>
void Knob<B>::mouseDown(const juce::MouseEvent& /*e*/)
{
    pressValue = binding.value();
    dragging = true;
    binding.begin();
}

template <typename B>
void Knob<B>::mouseDrag(const juce::MouseEvent& e)
{
    if (!dragging)
    {
        return;
    }
    const float moved = -static_cast<float>(e.getDistanceFromDragStartY()) / dragPixels;
    const float v = snapped(std::clamp(pressValue + moved, 0.0f, 1.0f), binding.steps());
    binding.set(v);
}

template <typename B>
void Knob<B>::mouseUp(const juce::MouseEvent& /*e*/)
{
    if (dragging)
    {
        dragging = false;
        binding.end();
    }
}

template <typename B>
void Knob<B>::mouseDoubleClick(const juce::MouseEvent& /*e*/)
{
    binding.begin();
    binding.set(binding.defaultValue());
    binding.end();
}

template class Knob<PerControl>;
template class Knob<Indexed>;
template class Knob<Closures>;

// ---------------------------------------------------------------------------
// The harness

juce::Image render(juce::Component& c, float scale, Renderer r)
{
    const int w = juce::roundToInt(static_cast<float>(c.getWidth()) * scale);
    const int h = juce::roundToInt(static_cast<float>(c.getHeight()) * scale);
    juce::Image image = r == Renderer::software ? juce::Image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType())
                                                : juce::Image(juce::Image::ARGB, w, h, true);
    juce::Graphics g(image);
    g.addTransform(juce::AffineTransform::scale(scale));
    c.paintEntireComponent(g, false);
    return image;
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

std::uint64_t pixelHash(const juce::Image& image)
{
    const juce::Image::BitmapData data(image, juce::Image::BitmapData::readOnly);
    std::uint64_t h = 14695981039346656037ULL;
    for (int y = 0; y < image.getHeight(); ++y)
    {
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const std::uint32_t argb = data.getPixelColour(x, y).getARGB();
            for (int b = 0; b < 4; ++b)
            {
                h ^= (argb >> (8U * static_cast<unsigned>(b))) & 0xffU;
                h *= 1099511628211ULL;
            }
        }
    }
    return h;
}

} // namespace anoesis::test::gui_binding
