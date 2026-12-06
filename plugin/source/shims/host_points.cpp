// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "host_points.hpp"

#include <algorithm>

namespace brutalis::shim
{

std::uint32_t vst3ParameterId(const juce::String& id)
{
    return juce::VST3ClientExtensions::convertJuceParameterId(id, JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS != 0);
}

std::uint32_t auParameterId(const juce::String& id)
{
    auto hash = static_cast<std::uint32_t>(id.hashCode());
#if JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS
    hash &= ~(std::uint32_t{1} << 31U);
#endif
    return hash;
}

void Shim::attach(juce::AudioProcessor& processor, PointSink& s)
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

int Shim::indexOf(std::uint32_t id) const noexcept
{
    const auto it = std::ranges::lower_bound(ids, id, {}, &std::pair<std::uint32_t, int>::first);
    return it != ids.end() && it->first == id ? it->second : -1;
}

Shim*& creatingShim() noexcept
{
    thread_local Shim* creating = nullptr;
    return creating;
}

} // namespace brutalis::shim
