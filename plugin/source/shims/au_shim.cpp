// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The AU (v2) shim (docs/interop/host-bridge.md#as-built). The plugin's AU
// target compiles JUCE's wrapper with its exported factory renamed (a compile
// definition: no JUCE file changes), so the factory the Info.plist names is
// this file's. It calls JUCE's factory (JuceAUFactory, which JUCE always
// exports) and replaces the instance's Open, Close and Lookup: Open lets the
// processor attach; Lookup hands back JUCE's methods, except SetParameter and
// ScheduleParameters, which first pass their events, with their buffer
// offsets, to the processor. JUCE's AU says it can't schedule, so it drops
// ramped events; the shim then sets their end value through JUCE's
// SetParameter, so the host sees where the ramp goes.

#include "host_points.hpp"
#include "instance_registry.hpp"

#include <AudioToolbox/AudioToolbox.h>

#include <atomic>
#include <span>

// The factory the Info.plist names is AU_EXPORT_PREFIX's
// (plugin/CMakeLists.txt): JUCE's is renamed there, ours is this file's.
#undef BrutalisAUFactory

// NOLINTNEXTLINE(readability-identifier-naming): JUCE's exported C name
extern "C" void* JuceAUFactory(const AudioComponentDescription* inDesc);

namespace
{

class AuShim final : public brutalis::shim::Shim
{
protected:
    [[nodiscard]] std::uint32_t formatId(const juce::String& id) const override
    {
        return brutalis::shim::auParameterId(id);
    }
};

brutalis::shim::InstanceRegistry<AuShim> registry;

// JUCE's methods, the same for every instance of its class.
using OpenFn = OSStatus (*)(void*, AudioComponentInstance);
using CloseFn = OSStatus (*)(void*);
using LookupFn = AudioComponentMethod (*)(SInt16);
using SetParameterFn = OSStatus (*)(void*, AudioUnitParameterID, AudioUnitScope, AudioUnitElement,
                                    AudioUnitParameterValue, UInt32);
using ScheduleFn = OSStatus (*)(void*, const AudioUnitParameterEvent*, UInt32);
std::atomic<OpenFn> juceOpen{nullptr};
std::atomic<CloseFn> juceClose{nullptr};
std::atomic<LookupFn> juceLookup{nullptr};

template <typename F>
F juceMethod(SInt16 selector) noexcept
{
    // AudioComponentMethod is a generic function pointer: each selector's
    // method has its own signature (AudioComponentPlugInInterface).
    return reinterpret_cast<F>(juceLookup.load(std::memory_order_acquire)(selector)); // NOLINT
}

// NOLINTNEXTLINE(misc-const-correctness): the AU method's C signature
OSStatus open(void* self, AudioComponentInstance instance)
{
    auto* shim = new AuShim; // NOLINT(cppcoreguidelines-owning-memory): owned by the registry until close()
    OSStatus result = noErr;
    {
        const brutalis::shim::Creating creating{*shim};
        result = juceOpen.load(std::memory_order_acquire)(self, instance);
    }
    if (result != noErr || !registry.add(self, shim))
    {
        delete shim; // NOLINT(cppcoreguidelines-owning-memory): this instance runs without points
    }
    return result;
}

// NOLINTNEXTLINE(misc-const-correctness): the AU method's C signature
OSStatus close(void* self)
{
    delete registry.remove(self); // NOLINT(cppcoreguidelines-owning-memory)
    return juceClose.load(std::memory_order_acquire)(self);
}

// NOLINTNEXTLINE(misc-const-correctness): the AU method's C signature
OSStatus setParameter(void* self, AudioUnitParameterID id, AudioUnitScope scope, AudioUnitElement element,
                      AudioUnitParameterValue value, UInt32 offset)
{
    // An offset is for the next render: a point. Offset 0 is any thread's
    // plain set, which JUCE's parameter carries to the block's start.
    if (offset > 0 && scope == kAudioUnitScope_Global)
    {
        if (const auto* s = registry.find(self))
        {
            s->send(s->indexOf(id), static_cast<int>(offset), value, 0);
        }
    }
    return juceMethod<SetParameterFn>(kAudioUnitSetParameterSelect)(self, id, scope, element, value, offset);
}

// NOLINTNEXTLINE(misc-const-correctness): the AU method's C signature
OSStatus scheduleParameters(void* self, const AudioUnitParameterEvent* events, UInt32 count)
{
    const std::span list{events, count};
    if (const auto* s = registry.find(self))
    {
        for (const auto& e : list)
        {
            if (e.scope != kAudioUnitScope_Global)
            {
                continue;
            }
            const int index = s->indexOf(e.parameter);
            if (e.eventType == kParameterEvent_Immediate)
            {
                s->send(index, static_cast<int>(e.eventValues.immediate.bufferOffset), e.eventValues.immediate.value,
                        0);
                continue;
            }
            // A ramp: its start value from its first frame, a line to its end
            // value at its last. A ramp that began in an earlier render comes
            // again with a negative start: only its line goes on.
            const auto& r = e.eventValues.ramp;
            const auto duration = static_cast<int>(r.durationInFrames);
            if (r.startBufferOffset >= 0)
            {
                s->send(index, r.startBufferOffset, r.startValue, 0);
            }
            s->send(index, r.startBufferOffset + duration, r.endValue, duration);
        }
    }
    const auto result = juceMethod<ScheduleFn>(kAudioUnitScheduleParametersSelect)(self, events, count);
    // JUCE drops ramps: their end value, so the host sees it.
    for (const auto& e : list)
    {
        if (e.eventType == kParameterEvent_Ramped)
        {
            juceMethod<SetParameterFn>(kAudioUnitSetParameterSelect)(self, e.parameter, e.scope, e.element,
                                                                     e.eventValues.ramp.endValue, 0);
        }
    }
    return result;
}

AudioComponentMethod lookup(SInt16 selector)
{
    switch (selector)
    {
    case kAudioUnitSetParameterSelect:
        return reinterpret_cast<AudioComponentMethod>(&setParameter); // NOLINT
    case kAudioUnitScheduleParametersSelect:
        return reinterpret_cast<AudioComponentMethod>(&scheduleParameters); // NOLINT
    default:
        return juceLookup.load(std::memory_order_acquire)(selector);
    }
}

} // namespace

// NOLINTNEXTLINE(readability-identifier-naming): the C name the Info.plist names
extern "C" __attribute__((visibility("default"))) void* BrutalisAUFactory(const AudioComponentDescription* inDesc)
{
    auto* plugIn = static_cast<AudioComponentPlugInInterface*>(JuceAUFactory(inDesc));
    if (plugIn == nullptr)
    {
        return nullptr;
    }
    juceOpen.store(plugIn->Open, std::memory_order_release);
    juceClose.store(plugIn->Close, std::memory_order_release);
    juceLookup.store(plugIn->Lookup, std::memory_order_release);
    plugIn->Open = &open;
    plugIn->Close = &close;
    plugIn->Lookup = &lookup;
    return plugIn;
}
