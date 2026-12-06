// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The shims in front of JUCE 9.0.5's unchanged VST3 and AU wrappers
// (docs/interop/host-bridge.md#as-built): they read the host's automation
// points with their sample offsets before JUCE's wrapper drops them, and pass
// them to the processor. The shim that creates an instance is the one its
// processor attaches to, from the processor's constructor, which JUCE's
// wrapper runs inside the shim's call on the same thread. The shim then maps
// the format's parameter IDs to the processor's parameter indices, as JUCE's
// wrapper makes them.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// JUCE's wrappers' default (juce_audio_plugin_client.h), which their IDs
// follow. The format targets set it; the shared code sees JUCE's default.
#ifndef JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS
#define JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS 1 // NOLINT(cppcoreguidelines-macro-usage): JUCE's switch
#endif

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
    /// reached along a line over the `ramp` samples before it (0 or 1: a
    /// step). On the audio thread, before the block.
    virtual void hostPoint(int index, int offset, float value, int ramp) noexcept = 0;

protected:
    PointSink() = default;
    ~PointSink() = default;
    PointSink(const PointSink&) = default;
    PointSink& operator=(const PointSink&) = default;
    PointSink(PointSink&&) = default;
    PointSink& operator=(PointSink&&) = default;
};

/// JUCE's parameter IDs in each format (its wrappers' formulas, which no JUCE
/// release can change without breaking every saved session).
/// VST3: VST3ClientExtensions::convertJuceParameterId().
[[nodiscard]] std::uint32_t vst3ParameterId(const juce::String& id);
/// AU: the ID's hashCode(), its top bit cleared for Studio One.
[[nodiscard]] std::uint32_t auParameterId(const juce::String& id);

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

    /// Called by the processor's constructor (through attachToCreatingShim()):
    /// the processor's parameters by their format IDs.
    void attach(juce::AudioProcessor& processor, PointSink& s);

    [[nodiscard]] bool attached() const noexcept
    {
        return sink != nullptr;
    }

    /// The processor's index for a format ID; -1 for none (JUCE's own bypass
    /// or MIDI-CC parameters).
    [[nodiscard]] int indexOf(std::uint32_t id) const noexcept;

    /// A point for the processor (none for index -1, or before attach()).
    void send(int index, int offset, float value, int ramp) const noexcept
    {
        if (sink != nullptr && index >= 0)
        {
            sink->hostPoint(index, offset, value, ramp);
        }
    }

protected:
    /// The format's ID for a JUCE parameter ID, as JUCE's wrapper makes it.
    [[nodiscard]] virtual std::uint32_t formatId(const juce::String& id) const = 0;

private:
    PointSink* sink = nullptr;
    std::vector<std::pair<std::uint32_t, int>> ids; ///< sorted by ID
};

/// The shim creating an instance on this thread, set around the call into
/// JUCE's factory (nullptr: none, the processor runs without points).
Shim*& creatingShim() noexcept;

/// From the processor's constructor: attach to the shim creating it, if any.
inline void attachToCreatingShim(juce::AudioProcessor& processor, PointSink& sink)
{
    if (auto* s = creatingShim())
    {
        s->attach(processor, sink);
    }
}

/// Sets creatingShim() for its lifetime.
class Creating
{
public:
    explicit Creating(Shim& shim) noexcept : previous(creatingShim())
    {
        creatingShim() = &shim;
    }
    ~Creating()
    {
        creatingShim() = previous;
    }
    Creating(const Creating&) = delete;
    Creating& operator=(const Creating&) = delete;
    Creating(Creating&&) = delete;
    Creating& operator=(Creating&&) = delete;

private:
    Shim* previous;
};

} // namespace brutalis::shim
