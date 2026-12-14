// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// What every minimal AU host here shares (the offset host, M1.9 task 3; the
// contract probe, M1.12 task 1): JUCE's parameter IDs, the component's
// factory registered in-process under a made-up description (nothing is
// installed), an instance created, and two renders compared byte for byte.

#pragma once

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace au_host
{

inline AudioUnitParameterID juceId(const char* id)
{
    UInt32 h = 0;
    for (const char* c = id; *c != 0; ++c)
    {
        h = (31U * h) + static_cast<UInt32>(static_cast<unsigned char>(*c));
    }
    return h & 0x7fffffffU;
}

inline AudioComponentDescription description()
{
    AudioComponentDescription d{};
    d.componentType = kAudioUnitType_MusicDevice;
    d.componentSubType = 'Tsub';
    d.componentManufacturer = 'Tman';
    return d;
}

inline AudioUnit create()
{
    auto desc = description(); // NOLINT(misc-const-correctness): the API takes it non-const
    AudioComponent component = AudioComponentFindNext(nullptr, &desc);
    AudioUnit unit = nullptr;
    if (component == nullptr || AudioComponentInstanceNew(component, &unit) != noErr)
    {
        std::fprintf(stderr, "cannot instantiate\n");
        std::exit(1);
    }
    return unit;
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

/// Loads the bundle and registers its factory (the function the component's
/// Info.plist names) under description(), as "Test: <name>". False, with the
/// reason printed, if it can't.
inline bool registerComponent(const std::string& path, const std::string& factoryName, CFStringRef name)
{
    const auto* url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(path.c_str()),
                                                              static_cast<CFIndex>(path.size()), true);
    auto* bundle = CFBundleCreate(nullptr, url);
    CFRelease(url);
    if (bundle == nullptr)
    {
        std::fprintf(stderr, "cannot load %s\n", path.c_str());
        return false;
    }
    if (!CFBundleLoadExecutable(bundle))
    {
        std::fprintf(stderr, "cannot load %s\n", path.c_str());
        CFRelease(bundle);
        return false;
    }
    // The bundle stays loaded, and so referenced, until the process ends: the
    // registered factory's code is in it.
    const auto* fn = CFStringCreateWithCString(nullptr, factoryName.c_str(), kCFStringEncodingUTF8);
    auto factory = reinterpret_cast<AudioComponentFactoryFunction>(CFBundleGetFunctionPointerForName(bundle, fn));
    CFRelease(fn);
    if (factory == nullptr)
    {
        std::fprintf(stderr, "no factory %s\n", factoryName.c_str());
        CFRelease(bundle);
        return false;
    }
    // The bundle stays referenced: the factory registered next is in it.
    const auto desc = description(); // NOLINT(clang-analyzer-osx.cocoa.RetainCount)
    AudioComponentRegister(&desc, name, 1, factory);
    return true;
}

} // namespace au_host
