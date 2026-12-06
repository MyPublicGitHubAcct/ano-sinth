// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "binding_candidates.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace anoesis::test::binding
{

namespace
{

constexpr int versionHint = 1;

/// The row's values as JUCE's NormalisableRange holds them: its interval (0
/// for continuous rows) and its range.
float intervalOf(const RowSpec& row) noexcept
{
    switch (row.kind)
    {
    case Kind::continuous:
        return 0.0f;
    case Kind::stepped:
        return (row.maximum - row.minimum) / static_cast<float>(std::max(row.steps - 1, 1));
    case Kind::toggle:
    case Kind::choice:
        return 1.0f;
    }
    return 0.0f;
}

/// Our own parameter: the normalised value in an atomic, everything else from
/// the row.
class OwnParameter final : public juce::AudioProcessorParameterWithID
{
public:
    OwnParameter(const RowSpec& rowIn, std::uint32_t indexIn, BindingCandidate& ownerIn)
        : juce::AudioProcessorParameterWithID(juce::ParameterID{rowIn.id, versionHint}, rowIn.name),
          row(rowIn),
          index(indexIn),
          owner(ownerIn),
          value(normalise(rowIn, rowIn.defaultValue))
    {
    }

    float getValue() const override
    {
        return value.load(std::memory_order_relaxed);
    }

    void setValue(float newValue) override
    {
        value.store(newValue, std::memory_order_relaxed);
        owner.changed(index, denormalise(row, newValue));
    }

    float getDefaultValue() const override
    {
        return normalise(row, row.defaultValue);
    }

    int getNumSteps() const override
    {
        switch (row.kind)
        {
        case Kind::continuous:
            return juce::AudioProcessor::getDefaultNumParameterSteps();
        case Kind::toggle:
            return 2;
        case Kind::stepped:
        case Kind::choice:
            return row.steps;
        }
        return juce::AudioProcessor::getDefaultNumParameterSteps();
    }

    bool isDiscrete() const override
    {
        return row.kind != Kind::continuous;
    }

    bool isBoolean() const override
    {
        return row.kind == Kind::toggle;
    }

    juce::String getText(float normalised, int /*maximumLength*/) const override
    {
        const float v = denormalise(row, normalised);
        switch (row.kind)
        {
        case Kind::toggle:
            return v > 0.5f ? "On" : "Off";
        case Kind::choice:
            return "entry " + juce::String(static_cast<int>(v));
        case Kind::continuous:
        case Kind::stepped:
            break;
        }
        return {v, 2};
    }

    float getValueForText(const juce::String& text) const override
    {
        if (row.kind == Kind::toggle)
        {
            return text.equalsIgnoreCase("on") ? 1.0f : 0.0f;
        }
        const auto t = row.kind == Kind::choice ? text.fromLastOccurrenceOf(" ", false, false) : text;
        return normalise(row, t.getFloatValue());
    }

private:
    const RowSpec& row;
    std::uint32_t index;
    BindingCandidate& owner;
    std::atomic<float> value;
};

std::unique_ptr<juce::RangedAudioParameter> juceParameter(const RowSpec& row)
{
    const juce::ParameterID id{row.id, versionHint};
    switch (row.kind)
    {
    case Kind::toggle:
        return std::make_unique<juce::AudioParameterBool>(id, row.name, row.defaultValue > 0.5f);
    case Kind::choice:
    {
        juce::StringArray entries;
        for (int i = 0; i < row.steps; ++i)
        {
            entries.add("entry " + juce::String(i));
        }
        return std::make_unique<juce::AudioParameterChoice>(id, row.name, entries, static_cast<int>(row.defaultValue));
    }
    case Kind::continuous:
    case Kind::stepped:
        break;
    }
    return std::make_unique<juce::AudioParameterFloat>(
        id, row.name, juce::NormalisableRange<float>{row.minimum, row.maximum, intervalOf(row)}, row.defaultValue);
}

} // namespace

std::vector<RowSpec> toyTable(std::size_t count)
{
    std::vector<RowSpec> rows;
    rows.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        RowSpec r;
        r.id = "toy.p" + std::to_string(i);
        r.name = "Toy " + std::to_string(i);
        // Of every 10 rows: 6 knobs 0-10, 1 bipolar, 1 stepped (Octave-like),
        // 1 switch, 1 menu: roughly the synth's mix.
        switch (i % 10)
        {
        case 6:
            r.kind = Kind::continuous;
            r.minimum = -10.0f;
            r.maximum = 10.0f;
            break;
        case 7:
            r.kind = Kind::stepped;
            r.minimum = -4.0f;
            r.maximum = 4.0f;
            r.steps = 9;
            break;
        case 8:
            r.kind = Kind::toggle;
            r.maximum = 1.0f;
            break;
        case 9:
            r.kind = Kind::choice;
            r.maximum = 7.0f;
            r.steps = 8;
            break;
        default:
            r.kind = Kind::continuous;
            r.maximum = 10.0f;
            r.defaultValue = 5.0f;
            break;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

float denormalise(const RowSpec& row, float normalised) noexcept
{
    const float n = std::clamp(normalised, 0.0f, 1.0f);
    float v = row.minimum + ((row.maximum - row.minimum) * n);
    const float interval = intervalOf(row);
    if (interval > 0.0f)
    {
        // As NormalisableRange::snapToLegalValue.
        v = row.minimum + (interval * std::floor(((v - row.minimum) / interval) + 0.5f));
    }
    return std::clamp(v, row.minimum, row.maximum);
}

float normalise(const RowSpec& row, float value) noexcept
{
    const float span = row.maximum - row.minimum;
    return span > 0.0f ? std::clamp((value - row.minimum) / span, 0.0f, 1.0f) : 0.0f;
}

ChangeQueue::ChangeQueue(std::size_t capacity)
    : slots(std::bit_ceil(std::max<std::size_t>(capacity, 2))), mask(slots.size() - 1)
{
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        slots[i].sequence.store(i, std::memory_order_relaxed);
    }
}

bool ChangeQueue::push(Change c) noexcept
{
    auto pos = head.load(std::memory_order_relaxed);
    for (;;)
    {
        auto& slot = slots[pos & mask];
        const auto seq = slot.sequence.load(std::memory_order_acquire);
        const auto diff = static_cast<std::ptrdiff_t>(seq) - static_cast<std::ptrdiff_t>(pos);
        if (diff == 0)
        {
            if (head.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
            {
                slot.change = c;
                slot.sequence.store(pos + 1, std::memory_order_release);
                return true;
            }
        }
        else if (diff < 0)
        {
            return false;
        }
        else
        {
            pos = head.load(std::memory_order_relaxed);
        }
    }
}

bool ChangeQueue::pop(Change& c) noexcept
{
    const auto pos = tail.load(std::memory_order_relaxed);
    auto& slot = slots[pos & mask];
    const auto seq = slot.sequence.load(std::memory_order_acquire);
    if (static_cast<std::ptrdiff_t>(seq) - static_cast<std::ptrdiff_t>(pos + 1) < 0)
    {
        return false;
    }
    c = slot.change;
    slot.sequence.store(pos + slots.size(), std::memory_order_release);
    tail.store(pos + 1, std::memory_order_relaxed);
    return true;
}

DirtyBits::DirtyBits(std::size_t rows) : words((rows + 63) / 64) {}

void DirtyBits::mark(std::uint32_t row) noexcept
{
    words[row / 64].fetch_or(std::uint64_t{1} << (row % 64), std::memory_order_release);
}

struct BindingCandidate::Listener final : juce::AudioProcessorValueTreeState::Listener
{
    Listener(BindingCandidate& ownerIn, std::uint32_t rowIn) : owner(&ownerIn), row(rowIn) {}
    void parameterChanged(const juce::String& /*id*/, float value) override
    {
        owner->changed(row, value);
    }
    BindingCandidate* owner;
    std::uint32_t row;
};

BindingCandidate::BindingCandidate(juce::AudioProcessor& processor, std::span<const RowSpec> rows, Settings settingsIn)
    : settings(settingsIn), table(rows.begin(), rows.end())
{
    switch (settings.delivery)
    {
    case Delivery::dirty:
        bits = std::make_unique<DirtyBits>(table.size());
        break;
    case Delivery::queue:
        queue = std::make_unique<ChangeQueue>(settings.queueCapacity);
        break;
    case Delivery::poll:
        break;
    }

    if (settings.mechanism == Mechanism::own)
    {
        for (std::uint32_t r = 0; r < table.size(); ++r)
        {
            auto p = std::make_unique<OwnParameter>(table[r], r, *this);
            parameters.push_back(p.get());
            processor.addParameter(p.release());
        }
    }
    else
    {
        juce::AudioProcessorValueTreeState::ParameterLayout layout;
        for (const auto& row : table)
        {
            layout.add(juceParameter(row));
        }
        state = std::make_unique<juce::AudioProcessorValueTreeState>(processor, nullptr, "toy", std::move(layout));
        for (std::uint32_t r = 0; r < table.size(); ++r)
        {
            const juce::String id{table[r].id};
            parameters.push_back(state->getParameter(id));
            raw.push_back(state->getRawParameterValue(id));
            if (settings.delivery != Delivery::poll)
            {
                listeners.push_back(std::make_unique<Listener>(*this, r));
                state->addParameterListener(id, listeners.back().get());
            }
        }
    }

    sent.resize(table.size());
    for (std::uint32_t r = 0; r < table.size(); ++r)
    {
        sent[r] = current(r);
    }
}

BindingCandidate::~BindingCandidate()
{
    if (state != nullptr)
    {
        for (std::uint32_t r = 0; r < listeners.size(); ++r)
        {
            state->removeParameterListener(juce::String{table[r].id}, listeners[r].get());
        }
    }
}

juce::AudioProcessorParameter& BindingCandidate::parameter(std::size_t row) const noexcept
{
    return *parameters[row];
}

std::size_t BindingCandidate::size() const noexcept
{
    return table.size();
}

void BindingCandidate::changed(std::uint32_t row, float value) noexcept
{
    switch (settings.delivery)
    {
    case Delivery::dirty:
        bits->mark(row);
        break;
    case Delivery::queue:
        if (!queue->push(Change{.row = row, .value = value}))
        {
            droppedCount.fetch_add(1, std::memory_order_relaxed);
        }
        break;
    case Delivery::poll:
        break;
    }
}

float BindingCandidate::current(std::uint32_t row) const noexcept
{
    if (settings.mechanism == Mechanism::apvts)
    {
        return raw[row]->load(std::memory_order_relaxed);
    }
    return denormalise(table[row], parameters[row]->getValue());
}

ToyProcessor::ToyProcessor() : juce::AudioProcessor(BusesProperties()) {}

} // namespace anoesis::test::binding
