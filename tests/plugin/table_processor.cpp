// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "table_processor.hpp"

#include "engine_midi.hpp"
#include "plugin_processor.hpp"

#include <anoesis/dsp/modulation/routing.hpp>
#include <anoesis/test/uniform.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <random>
#include <string>

namespace anoesis::test::table
{

interop::ParameterSpec specOf(const Row& row)
{
    interop::ParameterSpec spec;
    spec.id = std::string{row.id};
    spec.name = std::string{row.name};
    spec.kind = static_cast<interop::ParameterKind>(static_cast<int>(row.kind));
    spec.minimum = row.minimum;
    spec.maximum = row.maximum;
    spec.defaultValue = row.defaultValue;
    spec.steps = row.steps;
    for (const auto label : row.labels)
    {
        spec.labels.emplace_back(label);
    }
    return spec;
}

namespace
{

std::vector<interop::ParameterSpec> specsOf(const Table& t)
{
    std::vector<interop::ParameterSpec> specs;
    specs.reserve(t.rows.size());
    for (const auto& r : t.rows)
    {
        specs.push_back(specOf(r));
    }
    return specs;
}

} // namespace

float outputValue(const Table& t, const Output& o, const std::vector<float>& values) noexcept
{
    (void)t;
    const float a = values[static_cast<std::size_t>(o.a)];
    const float b = o.b >= 0 ? values[static_cast<std::size_t>(o.b)] : 0.0f;
    return o.law(a, b);
}

void applyDefaults(lib::Synth& synth, const Table& t, std::vector<float>& sent)
{
    std::vector<float> values;
    values.reserve(t.rows.size());
    for (const auto& r : t.rows)
    {
        values.push_back(r.defaultValue);
    }
    sent.clear();
    for (const auto& o : t.outputs)
    {
        const float v = outputValue(t, o, values);
        synth.setImmediately(o.param, v, o.index);
        sent.push_back(v);
    }
    // The fixed sources (slotOwners): preset state, not host parameters.
    for (std::size_t slot = 0; slot < dsp::modulation::slotCount; ++slot)
    {
        synth.setImmediately(Param::routeSource, static_cast<float>(dsp::modulation::slotOwners[slot]),
                             static_cast<std::uint8_t>(slot));
    }
}

script::Script tableScript(const Table& t, std::uint32_t seed)
{
    auto s = script::busyScript(0);
    std::mt19937 random{seed};
    const anoesis::test::UniformReal<float> uniform{.a = 0.0f, .b = 1.0f};
    const auto rowCount = t.rows.size();
    const auto total = 4 * rowCount;
    for (std::size_t i = 0; i < total; ++i)
    {
        // Each row in turn: 0, 1, a random value, its default.
        const auto pass = i % 4;
        const auto r = i / 4;
        float v = uniform(random);
        if (pass == 0)
        {
            v = 0.0f;
        }
        else if (pass == 1)
        {
            v = 1.0f;
        }
        else if (pass == 3)
        {
            v = normalisedOf(t.rows[r], t.rows[r].defaultValue);
        }
        const auto at = 150 + static_cast<int>((i * static_cast<std::size_t>(script::length - 3000)) / total);
        s.changes.push_back({.sample = at, .row = r, .normalised = v});
    }
    return s;
}

std::vector<float> renderReference(Settings settings, const script::Script& sc, int block)
{
    const auto& t = tableFor(settings);
    auto synth = std::make_unique<lib::Synth>(brutalis::sharedMinBlepTable(), 1);
    std::vector<float> sent;
    applyDefaults(*synth, t, sent);
    std::vector<float> values;
    values.reserve(t.rows.size());
    for (const auto& r : t.rows)
    {
        values.push_back(r.defaultValue);
    }
    synth->prepare({
        .sampleRate = static_cast<float>(script::rate),
        .maxBlockSize = static_cast<std::size_t>(block),
        .numChannels = 2,
    });
    std::vector<float> left(static_cast<std::size_t>(script::length));
    std::vector<float> right(static_cast<std::size_t>(script::length));
    std::vector<lib::EngineEvent> events;
    for (int start = 0; start < script::length; start += block)
    {
        const int n = std::min(block, script::length - start);
        events.clear();
        for (const auto& c : sc.changes)
        {
            if (c.sample >= start && c.sample < start + n)
            {
                values[c.row] = rowValueOf(t.rows[c.row], c.normalised);
            }
        }
        for (std::size_t i = 0; i < t.outputs.size(); ++i)
        {
            const float v = outputValue(t, t.outputs[i], values);
            if (std::bit_cast<std::uint32_t>(v) != std::bit_cast<std::uint32_t>(sent[i]))
            {
                sent[i] = v;
                lib::EngineEvent e;
                e.kind = lib::EventKind::parameter;
                e.param = t.outputs[i].param;
                e.index = t.outputs[i].index;
                e.value = v;
                events.push_back(e);
            }
        }
        for (const auto meta : sc.midi)
        {
            if (meta.samplePosition >= start && meta.samplePosition < start + n)
            {
                if (const auto m = brutalis::toEngineMidi(meta.getMessage()))
                {
                    lib::EngineEvent e;
                    e.offset = static_cast<std::size_t>(meta.samplePosition - start);
                    e.kind = lib::EventKind::midi;
                    e.midi = *m;
                    events.push_back(e);
                }
            }
        }
        std::array<float*, 2> channels{left.data() + start, right.data() + start};
        const juce::ScopedNoDenormals noDenormals;
        synth->process(dsp::AudioBlock{channels.data(), channels.size(), static_cast<std::size_t>(n)}, events);
    }
    std::vector<float> out;
    out.reserve(left.size() * 2);
    for (std::size_t i = 0; i < left.size(); ++i)
    {
        out.push_back(left[i]);
        out.push_back(right[i]);
    }
    return out;
}

TableProcessor::TableProcessor(Settings settings)
    : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      rows(&tableFor(settings)),
      synth(std::make_unique<lib::Synth>(brutalis::sharedMinBlepTable(), 1)),
      binding(*this, specsOf(*rows)),
      feed(brutalis::PluginProcessor::defaultEventCapacity)
{
    for (const auto& r : rows->rows)
    {
        values.push_back(r.defaultValue);
    }
    applyDefaults(*synth, *rows, sent);
    dirty.assign(rows->outputs.size(), 0);
    // Each row's readers, in output order.
    readersStart.assign(rows->rows.size() + 1, 0);
    for (const auto& o : rows->outputs)
    {
        ++readersStart[static_cast<std::size_t>(o.a) + 1];
        if (o.b >= 0)
        {
            ++readersStart[static_cast<std::size_t>(o.b) + 1];
        }
    }
    for (std::size_t r = 0; r < rows->rows.size(); ++r)
    {
        readersStart[r + 1] += readersStart[r];
    }
    readers.assign(readersStart.back(), 0);
    auto next = readersStart;
    for (std::size_t i = 0; i < rows->outputs.size(); ++i)
    {
        const auto& o = rows->outputs[i];
        readers[next[static_cast<std::size_t>(o.a)]++] = static_cast<std::uint32_t>(i);
        if (o.b >= 0)
        {
            readers[next[static_cast<std::size_t>(o.b)]++] = static_cast<std::uint32_t>(i);
        }
    }
}

TableProcessor::~TableProcessor() = default;

void TableProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    synth->prepare(dsp::ProcessSpec{
        .sampleRate = static_cast<float>(sampleRate),
        .maxBlockSize = static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 1)),
        .numChannels = 2,
    });
}

void TableProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto n = static_cast<std::size_t>(buffer.getNumSamples());
    const std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    feed.begin(*synth, dsp::AudioBlock{channels.data(), channels.size(), n});
    eventCount = 0;

    // The changed rows mark the outputs that read them.
    bool any = false;
    binding.drain(
        [&](interop::ParameterChange c)
        {
            values[c.row] = c.value;
            for (auto i = readersStart[c.row]; i < readersStart[c.row + 1]; ++i)
            {
                dirty[readers[i]] = 1;
            }
            any = true;
        });
    // Each marked output, in table order, sent if its value changed.
    if (any)
    {
        for (std::size_t i = 0; i < dirty.size(); ++i)
        {
            if (dirty[i] == 0)
            {
                continue;
            }
            dirty[i] = 0;
            const auto& o = rows->outputs[i];
            const float v = outputValue(*rows, o, values);
            if (std::bit_cast<std::uint32_t>(v) == std::bit_cast<std::uint32_t>(sent[i]))
            {
                continue;
            }
            sent[i] = v;
            lib::EngineEvent e;
            e.kind = lib::EventKind::parameter;
            e.param = o.param;
            e.index = o.index;
            e.value = v;
            feed.add(0, e);
            ++eventCount;
        }
    }

    for (const auto meta : midi)
    {
        const auto m = brutalis::toEngineMidi(meta.getMessage());
        if (!m)
        {
            continue;
        }
        lib::EngineEvent e;
        e.kind = lib::EventKind::midi;
        e.midi = *m;
        feed.add(static_cast<std::size_t>(std::max(meta.samplePosition, 0)), e);
    }
    feed.finish();
}

} // namespace anoesis::test::table
