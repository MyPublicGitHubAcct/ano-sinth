// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.9 task 3, round 2 (an experiment): shims in front of JUCE 9.0.5's
// unchanged VST3 and AU wrappers, which read the host's automation points
// with their sample offsets before JUCE's wrapper drops them. The shim that
// creates an instance waits for the processor to attach (from its
// constructor, which JUCE's wrapper runs inside the shim's call), then maps
// the format's parameter IDs to the processor's indices.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// JUCE's wrappers' default (juce_audio_plugin_client.h), which the IDs follow.
#ifndef JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS
#define JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS 1
#endif

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace brutalis::shim
{

/// What takes the points: the processor.
class PointSink
{
public:
    /// From `offset` in the next block, parameter `index` holds `value`,
    /// reached linearly over the `ramp` samples before (0 or 1: a step).
    virtual void hostPoint(int index, int offset, float value, int ramp) noexcept = 0;

protected:
    PointSink() = default;
    ~PointSink() = default;
    PointSink(const PointSink&) = default;
    PointSink& operator=(const PointSink&) = default;
    PointSink(PointSink&&) = default;
    PointSink& operator=(PointSink&&) = default;
};

/// A shim instance: one per plugin instance.
class Shim
{
public:
    Shim() = default;
    virtual ~Shim() = default;
    Shim(const Shim&) = delete;
    Shim& operator=(const Shim&) = delete;
    Shim(Shim&&) = delete;
    Shim& operator=(Shim&&) = delete;

    /// Called by the processor's constructor (through attachToCreatingShim()).
    void attach(juce::AudioProcessor& processor, PointSink& s)
    {
        sink = &s;
        const auto& parameters = processor.getParameters();
        ids.clear();
        ids.reserve(static_cast<std::size_t>(parameters.size()));
        for (int i = 0; i < parameters.size(); ++i)
        {
            if (const auto* hosted = dynamic_cast<const juce::HostedAudioProcessorParameter*>(parameters[i]))
            {
                ids.emplace_back(formatId(hosted->getParameterID()), i);
            }
        }
        std::ranges::sort(ids);
    }

    [[nodiscard]] bool attached() const noexcept
    {
        return sink != nullptr;
    }

protected:
    /// The format's ID for a JUCE parameter ID, as JUCE's wrapper makes it.
    [[nodiscard]] virtual std::uint32_t formatId(const juce::String& id) const = 0;

    /// The processor's index for a format ID; -1 for none (JUCE's own bypass
    /// or MIDI-CC parameters).
    [[nodiscard]] int indexOf(std::uint32_t id) const noexcept
    {
        const auto it = std::ranges::lower_bound(ids, id, {}, &std::pair<std::uint32_t, int>::first);
        return it != ids.end() && it->first == id ? it->second : -1;
    }

    void send(int index, int offset, float value, int ramp) const noexcept
    {
        if (sink != nullptr && index >= 0)
        {
            sink->hostPoint(index, offset, value, ramp);
        }
    }

private:
    PointSink* sink = nullptr;
    std::vector<std::pair<std::uint32_t, int>> ids;
};

/// The shim creating an instance on this thread, set around the call into
/// JUCE's factory.
Shim*& creatingShim() noexcept;

/// From the processor's constructor: attach to the shim creating it, if any.
inline void attachToCreatingShim(juce::AudioProcessor& processor, PointSink& sink)
{
    if (auto* s = creatingShim())
    {
        s->attach(processor, sink);
    }
}

} // namespace brutalis::shim
