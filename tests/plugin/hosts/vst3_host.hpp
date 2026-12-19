// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// What every minimal VST3 host here shares (the offset host, M1.9 task 3; the
// contract probe, M1.12 task 1): the event, parameter and stream interfaces
// in memory, JUCE's parameter IDs, the module loaded as a host loads it on
// each platform, a component created and destroyed, and two renders compared
// byte for byte. A host compiles the SDK's funknown.cpp with INIT_CLASS_IID
// first, once.

#pragma once

#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/base/ipluginbase.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/vst/ivstevents.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
#include <pluginterfaces/vst/ivstprocesscontext.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#elif defined(_WIN32)
#include <windows.h> // NOMINMAX comes from CMake, ahead of the SDK's own include of it
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace vst3_host
{
using namespace Steinberg;
using namespace Steinberg::Vst;

#define NO_REFS                                                                                                        \
    uint32 PLUGIN_API addRef() override                                                                                \
    {                                                                                                                  \
        return 1;                                                                                                      \
    }                                                                                                                  \
    uint32 PLUGIN_API release() override                                                                               \
    {                                                                                                                  \
        return 1;                                                                                                      \
    }

struct Queue final : IParamValueQueue
{
    ParamID id = 0;
    std::vector<std::pair<int32, ParamValue>> points;
    tresult PLUGIN_API queryInterface(const TUID /*iid*/, void** obj) override
    {
        *obj = nullptr;
        return kNoInterface;
    }
    NO_REFS
    ParamID PLUGIN_API getParameterId() override
    {
        return id;
    }
    int32 PLUGIN_API getPointCount() override
    {
        return static_cast<int32>(points.size());
    }
    tresult PLUGIN_API getPoint(int32 index, int32& offset, ParamValue& value) override
    {
        offset = points[static_cast<size_t>(index)].first;
        value = points[static_cast<size_t>(index)].second;
        return kResultOk;
    }
    tresult PLUGIN_API addPoint(int32 /*offset*/, ParamValue /*value*/, int32& /*index*/) override
    {
        return kResultFalse;
    }
};

struct Changes final : IParameterChanges
{
    std::vector<Queue*> queues;
    tresult PLUGIN_API queryInterface(const TUID /*iid*/, void** obj) override
    {
        *obj = nullptr;
        return kNoInterface;
    }
    NO_REFS
    int32 PLUGIN_API getParameterCount() override
    {
        return static_cast<int32>(queues.size());
    }
    IParamValueQueue* PLUGIN_API getParameterData(int32 index) override
    {
        return queues[static_cast<size_t>(index)];
    }
    IParamValueQueue* PLUGIN_API addParameterData(const ParamID& /*id*/, int32& /*index*/) override
    {
        return nullptr;
    }
};

struct Events final : IEventList
{
    std::vector<Event> events;
    tresult PLUGIN_API queryInterface(const TUID /*iid*/, void** obj) override
    {
        *obj = nullptr;
        return kNoInterface;
    }
    NO_REFS
    int32 PLUGIN_API getEventCount() override
    {
        return static_cast<int32>(events.size());
    }
    tresult PLUGIN_API getEvent(int32 index, Event& e) override
    {
        e = events[static_cast<size_t>(index)];
        return kResultOk;
    }
    tresult PLUGIN_API addEvent(Event& /*e*/) override
    {
        return kResultFalse;
    }
};

/// A stream in memory, for the component's getState() and setState().
struct Stream final : IBStream
{
    std::vector<char> bytes;
    int64 position = 0;
    tresult PLUGIN_API queryInterface(const TUID /*iid*/, void** obj) override
    {
        *obj = nullptr;
        return kNoInterface;
    }
    NO_REFS
    tresult PLUGIN_API read(void* buffer, int32 numBytes, int32* numBytesRead) override
    {
        const auto available = static_cast<int64>(bytes.size()) - position;
        const auto n = static_cast<int32>(std::clamp<int64>(numBytes, 0, std::max<int64>(available, 0)));
        std::memcpy(buffer, bytes.data() + position, static_cast<size_t>(n));
        position += n;
        if (numBytesRead != nullptr)
        {
            *numBytesRead = n;
        }
        return kResultOk;
    }
    tresult PLUGIN_API write(void* buffer, int32 numBytes, int32* numBytesWritten) override
    {
        const auto end = static_cast<size_t>(position) + static_cast<size_t>(numBytes);
        bytes.resize(std::max(bytes.size(), end));
        std::memcpy(bytes.data() + position, buffer, static_cast<size_t>(numBytes));
        position += numBytes;
        if (numBytesWritten != nullptr)
        {
            *numBytesWritten = numBytes;
        }
        return kResultOk;
    }
    tresult PLUGIN_API seek(int64 pos, int32 mode, int64* result) override
    {
        auto base = static_cast<int64>(bytes.size()); // kIBSeekEnd
        if (mode == kIBSeekSet)
        {
            base = 0;
        }
        else if (mode == kIBSeekCur)
        {
            base = position;
        }
        position = std::clamp<int64>(base + pos, 0, static_cast<int64>(bytes.size()));
        if (result != nullptr)
        {
            *result = position;
        }
        return kResultOk;
    }
    tresult PLUGIN_API tell(int64* pos) override
    {
        *pos = position;
        return kResultOk;
    }
};

/// JUCE's VST3 parameter ID: the ID's String::hashCode(), Studio One's top
/// bit cleared.
inline ParamID juceId(const char* id)
{
    uint32 h = 0;
    for (const char* c = id; *c != 0; ++c)
    {
        h = (31U * h) + static_cast<uint32>(static_cast<unsigned char>(*c));
    }
    return h & 0x7fffffffU;
}

using FactoryFn = IPluginFactory* (*)();

/// The module's factory, loaded as a host loads it on each platform (the
/// module's entry function first).
inline IPluginFactory* loadFactory(const std::filesystem::path& bundle)
{
#if defined(__APPLE__)
    const auto path = bundle.string();
    const auto* url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(path.c_str()),
                                                              static_cast<CFIndex>(path.size()), true);
    auto* module = CFBundleCreate(nullptr, url);
    CFRelease(url);
    if (module == nullptr)
    {
        return nullptr;
    }
    if (!CFBundleLoadExecutable(module))
    {
        CFRelease(module);
        return nullptr;
    }
    // The bundle stays loaded, and so referenced, until the process ends: the
    // factory's code is in it.
    using EntryFn = bool (*)(CFBundleRef);
    auto entry = reinterpret_cast<EntryFn>(CFBundleGetFunctionPointerForName(module, CFSTR("bundleEntry")));
    auto factory = reinterpret_cast<FactoryFn>(CFBundleGetFunctionPointerForName(module, CFSTR("GetPluginFactory")));
#elif defined(_WIN32)
#if defined(_M_ARM64)
    const char* arch = "arm64-win";
#else
    const char* arch = "x86_64-win";
#endif
    const auto binary = bundle / "Contents" / arch / bundle.filename();
    auto* module = LoadLibraryW(binary.wstring().c_str());
    if (module == nullptr)
    {
        return nullptr;
    }
    using EntryFn = bool (*)();
    auto entry = reinterpret_cast<EntryFn>(GetProcAddress(module, "InitDll"));
    auto factory = reinterpret_cast<FactoryFn>(GetProcAddress(module, "GetPluginFactory"));
#else
#if defined(__aarch64__)
    const char* arch = "aarch64-linux";
#else
    const char* arch = "x86_64-linux";
#endif
    const auto binary = bundle / "Contents" / arch / (bundle.stem().string() + ".so");
    auto* module = dlopen(binary.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (module == nullptr)
    {
        return nullptr;
    }
    using EntryFn = bool (*)(void*);
    auto entry = reinterpret_cast<EntryFn>(dlsym(module, "ModuleEntry"));
    auto factory = reinterpret_cast<FactoryFn>(dlsym(module, "GetPluginFactory"));
#endif
    if (entry == nullptr || factory == nullptr)
    {
        return nullptr; // NOLINT(clang-analyzer-osx.cocoa.RetainCount): the host exits on it
    }
#if defined(__APPLE__)
    entry(module);
#elif defined(_WIN32)
    entry();
#else
    entry(module);
#endif
    return factory();
}

inline IComponent* create(IPluginFactory* factory)
{
    // The audio component's class.
    PClassInfo info{};
    for (int32 i = 0; i < factory->countClasses(); ++i)
    {
        factory->getClassInfo(i, &info);
        if (std::strcmp(info.category, kVstAudioEffectClass) == 0)
        {
            break;
        }
    }
    IComponent* component = nullptr;
    if (factory->createInstance(info.cid, IComponent::iid, reinterpret_cast<void**>(&component)) != kResultOk)
    {
        std::fprintf(stderr, "createInstance failed\n");
        std::exit(1);
    }
    component->initialize(nullptr);
    return component;
}

inline void destroy(IComponent* component)
{
    component->terminate();
    component->release();
}

/// Each byte the same: a render repeats exactly, or moves.
inline bool same(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

inline bool same(const std::vector<float>& a, const std::vector<float>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (!same(a[i], b[i]))
        {
            return false;
        }
    }
    return true;
}

} // namespace vst3_host
