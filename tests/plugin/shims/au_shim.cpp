// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The AU (v2) shim (M1.9 task 3, round 2, an experiment). The plugin's AU
// target compiles JUCE's wrapper with its exported factory renamed (a compile
// definition: no JUCE file changes), so the factory the Info.plist names is
// this file's. It calls JUCE's factory (JuceAUFactory, always exported) and
// replaces the instance's Open and Lookup: Open lets the processor attach;
// Lookup hands back JUCE's methods, except SetParameter and
// ScheduleParameters, which first pass the event, with its buffer offset, to
// the processor. JUCE's AU says it can't schedule, so it drops ramped events;
// the shim sets their end value through JUCE's SetParameter after them.

#include "host_points.hpp"

#include <AudioToolbox/AudioToolbox.h>

#include <array>
#include <atomic>

#undef BrutalisAUFactory

extern "C" void* JuceAUFactory(const AudioComponentDescription* inDesc);

namespace
{

class AuShim final : public brutalis::shim::Shim
{
public:
    using brutalis::shim::Shim::send;

    [[nodiscard]] int index(AudioUnitParameterID id) const noexcept
    {
        return indexOf(id);
    }

private:
    [[nodiscard]] std::uint32_t formatId(const juce::String& id) const override
    {
        auto hash = static_cast<std::uint32_t>(id.hashCode());
#if JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS
        hash &= ~(std::uint32_t{1} << 31U);
#endif
        return hash;
    }
};

/// The instances: JUCE's instance pointer (each method's `self`) and its
/// shim. Registered at Open, removed at Close; read on the audio thread.
struct Entry
{
    std::atomic<void*> self{nullptr};
    AuShim* shim = nullptr;
};
std::array<Entry, 128> registry;

AuShim* shimOf(void* self) noexcept
{
    for (auto& e : registry)
    {
        if (e.self.load(std::memory_order_acquire) == self)
        {
            return e.shim;
        }
    }
    return nullptr;
}

// JUCE's methods, the same for every instance of its class.
using OpenFn = OSStatus (*)(void*, AudioComponentInstance);
using CloseFn = OSStatus (*)(void*);
using LookupFn = AudioComponentMethod (*)(SInt16);
using SetParameterFn = OSStatus (*)(void*, AudioUnitParameterID, AudioUnitScope, AudioUnitElement,
                                    AudioUnitParameterValue, UInt32);
using ScheduleFn = OSStatus (*)(void*, const AudioUnitParameterEvent*, UInt32);
OpenFn juceOpen = nullptr;
CloseFn juceClose = nullptr;
LookupFn juceLookup = nullptr;

SetParameterFn juceSetParameter() noexcept
{
    return reinterpret_cast<SetParameterFn>(juceLookup(kAudioUnitSetParameterSelect));
}

OSStatus open(void* self, AudioComponentInstance instance)
{
    auto* shim = new AuShim;
    auto*& creating = brutalis::shim::creatingShim();
    creating = shim;
    const auto result = juceOpen(self, instance);
    creating = nullptr;
    for (auto& e : registry)
    {
        void* expected = nullptr;
        if (e.shim == nullptr && e.self.load() == nullptr)
        {
            e.shim = shim;
            if (e.self.compare_exchange_strong(expected, self))
            {
                return result;
            }
        }
    }
    delete shim; // full: this instance runs without points
    return result;
}

OSStatus close(void* self)
{
    for (auto& e : registry)
    {
        if (e.self.load() == self)
        {
            e.self.store(nullptr);
            delete e.shim;
            e.shim = nullptr;
        }
    }
    return juceClose(self);
}

OSStatus setParameter(void* self, AudioUnitParameterID id, AudioUnitScope scope, AudioUnitElement element,
                      AudioUnitParameterValue value, UInt32 offset)
{
    // An offset is for the next render: a point. Offset 0 is any thread's
    // plain set, which JUCE's parameter carries to the block's start.
    if (offset > 0 && scope == kAudioUnitScope_Global)
    {
        if (const auto* s = shimOf(self))
        {
            s->send(s->index(id), static_cast<int>(offset), value, 0);
        }
    }
    return juceSetParameter()(self, id, scope, element, value, offset);
}

OSStatus scheduleParameters(void* self, const AudioUnitParameterEvent* events, UInt32 count)
{
    const auto* s = shimOf(self);
    for (UInt32 i = 0; i < count; ++i)
    {
        const auto& e = events[i];
        if (s == nullptr || e.scope != kAudioUnitScope_Global)
        {
            continue;
        }
        const int index = s->index(e.parameter);
        if (e.eventType == kParameterEvent_Immediate)
        {
            s->send(index, static_cast<int>(e.eventValues.immediate.bufferOffset), e.eventValues.immediate.value, 0);
        }
        else
        {
            const auto& r = e.eventValues.ramp;
            const auto duration = static_cast<int>(r.durationInFrames);
            s->send(index, r.startBufferOffset, r.startValue, 0);
            s->send(index, r.startBufferOffset + duration, r.endValue, duration);
        }
    }
    const auto result =
        reinterpret_cast<ScheduleFn>(juceLookup(kAudioUnitScheduleParametersSelect))(self, events, count);
    // JUCE drops ramps: their end value, so the parameter shows it.
    for (UInt32 i = 0; i < count; ++i)
    {
        const auto& e = events[i];
        if (e.eventType == kParameterEvent_Ramped)
        {
            juceSetParameter()(self, e.parameter, e.scope, e.element, e.eventValues.ramp.endValue, 0);
        }
    }
    return result;
}

AudioComponentMethod lookup(SInt16 selector)
{
    switch (selector)
    {
    case kAudioUnitSetParameterSelect:
        return reinterpret_cast<AudioComponentMethod>(&setParameter);
    case kAudioUnitScheduleParametersSelect:
        return reinterpret_cast<AudioComponentMethod>(&scheduleParameters);
    default:
        return juceLookup(selector);
    }
}

} // namespace

extern "C" __attribute__((visibility("default"))) void* BrutalisAUFactory(const AudioComponentDescription* inDesc)
{
    auto* plugIn = static_cast<AudioComponentPlugInInterface*>(JuceAUFactory(inDesc));
    if (plugIn == nullptr)
    {
        return nullptr;
    }
    juceOpen = plugIn->Open;
    juceClose = plugIn->Close;
    juceLookup = plugIn->Lookup;
    plugIn->Open = &open;
    plugIn->Close = &close;
    plugIn->Lookup = &lookup;
    return plugIn;
}
