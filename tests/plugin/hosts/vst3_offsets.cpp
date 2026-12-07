// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// A minimal VST3 host (docs/interop/host-bridge.md#as-built; CTest, label
// "offsets"): does a parameter jump at a sample offset reach the plugin's
// output at that sample? Renders the init patch holding a chord, in blocks of
// 512; in block 10 Main Volume jumps from 1 to 0.3 at an offset, as VST3 sends
// a jump (the old value at offset - 1, the new at offset). The output must
// first move there, at offsets 0, 200 and 511, and the same render twice must
// be the same. Each render is a new instance given the same saved state, as a
// reopened project gives it (docs/interop/session-state.md#as-built): the
// state holds the engine's seed, so the drift is the same in every render.
//
// usage: vst3_offsets <bundle.vst3>

// The host defines the interfaces' IDs: the SDK's way is to compile
// funknown.cpp with INIT_CLASS_IID.
#define INIT_CLASS_IID
#include <pluginterfaces/base/funknown.cpp> // NOLINT(bugprone-suspicious-include)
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
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace
{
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
ParamID juceId(const char* id)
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
IPluginFactory* loadFactory(const std::filesystem::path& bundle)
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

IComponent* create(IPluginFactory* factory)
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

void destroy(IComponent* component)
{
    component->terminate();
    component->release();
}

/// A new instance's state, saved: what a project holds.
std::vector<char> savedState(IPluginFactory* factory)
{
    auto* component = create(factory);
    Stream stream;
    component->getState(&stream);
    destroy(component);
    return stream.bytes;
}

std::vector<float> render(IPluginFactory* factory, const std::vector<char>& state, int offset, bool jump)
{
    auto* component = create(factory);
    Stream stream;
    stream.bytes = state;
    if (component->setState(&stream) != kResultOk)
    {
        std::fprintf(stderr, "setState failed\n");
        std::exit(1);
    }
    IAudioProcessor* processor = nullptr;
    component->queryInterface(IAudioProcessor::iid, reinterpret_cast<void**>(&processor));
    SpeakerArrangement stereo = SpeakerArr::kStereo;
    processor->setBusArrangements(nullptr, 0, &stereo, 1);
    component->activateBus(kAudio, kOutput, 0, true);
    component->activateBus(kEvent, kInput, 0, true);
    ProcessSetup setup{
        .processMode = kRealtime,
        .symbolicSampleSize = kSample32,
        .maxSamplesPerBlock = 512,
        .sampleRate = 48000.0,
    };
    processor->setupProcessing(setup);
    component->setActive(true);
    processor->setProcessing(true);

    std::vector<float> left(512);
    std::vector<float> right(512);
    std::array<float*, 2> channels{left.data(), right.data()};
    AudioBusBuffers out{};
    out.numChannels = 2;
    out.channelBuffers32 = channels.data();
    std::vector<float> rendered;
    Queue volume;
    volume.id = juceId("main.volume");
    for (int block = 0; block < 16; ++block)
    {
        Events events;
        if (block == 0)
        {
            for (const int16 key : {int16{48}, int16{55}, int16{60}, int16{64}})
            {
                Event e{};
                e.type = Event::kNoteOnEvent;
                e.sampleOffset = 0;
                e.noteOn.pitch = key;
                e.noteOn.velocity = 0.8f;
                e.noteOn.noteId = -1;
                events.events.push_back(e);
            }
        }
        Changes changes;
        if (jump && block == 10)
        {
            volume.points.clear();
            if (offset > 0)
            {
                volume.points.emplace_back(offset - 1, 1.0);
            }
            volume.points.emplace_back(offset, 0.3);
            changes.queues.push_back(&volume);
        }
        ProcessData data{};
        data.processMode = kRealtime;
        data.symbolicSampleSize = kSample32;
        data.numSamples = 512;
        data.numOutputs = 1;
        data.outputs = &out;
        data.inputEvents = &events;
        data.inputParameterChanges = &changes;
        processor->process(data);
        for (int i = 0; i < 512; ++i)
        {
            rendered.push_back(left[static_cast<size_t>(i)]);
        }
    }
    processor->setProcessing(false);
    component->setActive(false);
    processor->release();
    destroy(component);
    return rendered;
}

/// Each byte the same: a render repeats exactly, or moves.
bool same(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool same(const std::vector<float>& a, const std::vector<float>& b)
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

int run(int argc, const char* const* argv)
{
    if (argc != 2)
    {
        std::fprintf(stderr, "usage: vst3_offsets <bundle.vst3>\n");
        return 2;
    }
    auto* factory = loadFactory(std::filesystem::path{argv[1]});
    if (factory == nullptr)
    {
        std::fprintf(stderr, "cannot load %s\n", argv[1]);
        return 1;
    }
    const auto state = savedState(factory);
    int failures = 0;
    for (const int offset : {0, 200, 511})
    {
        const auto plain = render(factory, state, offset, false);
        const auto again = render(factory, state, offset, false);
        const auto moved = render(factory, state, offset, true);
        int first = -1;
        for (std::size_t i = 0; i < plain.size(); ++i)
        {
            if (!same(plain[i], moved[i]))
            {
                first = static_cast<int>(i) - (10 * 512);
                break;
            }
        }
        const bool repeatable = same(plain, again);
        const bool pass = repeatable && first == offset;
        failures += pass ? 0 : 1;
        std::printf(
            "%s: a jump at offset %d of block 10 first moves the output at offset %d (renders repeatable: %s)\n",
            pass ? "pass" : "FAIL", offset, first, repeatable ? "yes" : "no");
    }
    factory->release();
    return failures == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) // NOLINT(misc-const-correctness): main's signature
{
    try
    {
        return run(argc, argv);
    }
    catch (...)
    {
        std::fprintf(stderr, "vst3_offsets: an exception\n");
        return 1;
    }
}
