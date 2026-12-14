// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The plugin's contract as an AU host reads it (M1.12 task 1, stage 1;
// docs/plugin/host-contract.md): the component's type, name and version from
// its Info.plist, the channel configurations and buses, the latency and the
// tail it reports, and what an offline render does: offline set before
// initialising, or switched on after (JUCE prepares again under the callback
// lock: how long the host's call takes), each against a real-time render of
// the same saved state. Registers the factory in-process (nothing is
// installed). Prints Markdown tables; changes nothing. Never prints the
// subtype or the manufacturer, the identity codes.
//
// usage: au_contract <bundle.component> <factory function>

#include "au_host.hpp"

#include <chrono>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace au_host;

namespace
{

std::string text(CFStringRef s)
{
    if (s == nullptr)
    {
        return {};
    }
    std::vector<char> buffer(512);
    CFStringGetCString(s, buffer.data(), static_cast<CFIndex>(buffer.size()), kCFStringEncodingUTF8);
    return buffer.data();
}

/// The Info.plist's first AudioComponents entry: its type, name and version.
void printComponent(const std::string& path)
{
    std::printf("### The component\n\n| what | value |\n|---|---|\n");
    const auto* url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(path.c_str()),
                                                              static_cast<CFIndex>(path.size()), true);
    auto* bundle = CFBundleCreate(nullptr, url);
    CFRelease(url);
    const auto* list = static_cast<CFArrayRef>(CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("AudioComponents")));
    if (list != nullptr && CFArrayGetCount(list) > 0)
    {
        const auto* entry = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, 0));
        const auto* type = static_cast<CFStringRef>(CFDictionaryGetValue(entry, CFSTR("type")));
        const auto* name = static_cast<CFStringRef>(CFDictionaryGetValue(entry, CFSTR("name")));
        const auto* version = static_cast<CFNumberRef>(CFDictionaryGetValue(entry, CFSTR("version")));
        const auto* sandbox = CFDictionaryGetValue(entry, CFSTR("sandboxSafe"));
        const auto* tags = static_cast<CFArrayRef>(CFDictionaryGetValue(entry, CFSTR("tags")));
        SInt64 v = 0;
        if (version != nullptr)
        {
            CFNumberGetValue(version, kCFNumberSInt64Type, &v);
        }
        std::printf("| type | %s |\n", text(type).c_str());
        std::printf("| name | %s |\n", text(name).c_str());
        const auto u = static_cast<unsigned long long>(v);
        std::printf("| version | %llu (%llu.%llu.%llu) |\n", u, u >> 16U, (u >> 8U) & 0xffU, u & 0xffU);
        const char* safe = "absent";
        if (sandbox != nullptr)
        {
            safe = sandbox == kCFBooleanTrue ? "true" : "false";
        }
        std::printf("| sandboxSafe | %s |\n", safe);
        std::string tagText;
        for (CFIndex i = 0; tags != nullptr && i < CFArrayGetCount(tags); ++i)
        {
            tagText += (i > 0 ? ", " : "") + text(static_cast<CFStringRef>(CFArrayGetValueAtIndex(tags, i)));
        }
        std::printf("| tags | %s |\n", tagText.c_str());
    }
    std::printf("\n");
    CFRelease(bundle);
}

void printChannels()
{
    auto* unit = create();
    std::printf("### Channels and buses\n\n| what | value |\n|---|---|\n");
    UInt32 size = 0;
    Boolean writable = 0;
    if (AudioUnitGetPropertyInfo(unit, kAudioUnitProperty_SupportedNumChannels, kAudioUnitScope_Global, 0, &size,
                                 &writable) == noErr)
    {
        std::vector<AUChannelInfo> infos(size / sizeof(AUChannelInfo));
        AudioUnitGetProperty(unit, kAudioUnitProperty_SupportedNumChannels, kAudioUnitScope_Global, 0, infos.data(),
                             &size);
        std::string configs;
        for (const auto& c : infos)
        {
            configs += (configs.empty() ? "" : ", ") + std::to_string(c.inChannels) + " in, " +
                       std::to_string(c.outChannels) + " out";
        }
        std::printf("| SupportedNumChannels | %s |\n", configs.c_str());
    }
    for (const auto scope : {kAudioUnitScope_Input, kAudioUnitScope_Output})
    {
        UInt32 count = 0;
        UInt32 countSize = sizeof(count);
        AudioUnitGetProperty(unit, kAudioUnitProperty_ElementCount, scope, 0, &count, &countSize);
        std::printf("| %s buses | %u |\n", scope == kAudioUnitScope_Input ? "input" : "output",
                    static_cast<unsigned>(count));
    }
    // Mono out: does the stream format take one channel?
    AudioStreamBasicDescription format{};
    format.mSampleRate = 48000.0;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsNonInterleaved | kAudioFormatFlagIsPacked;
    format.mBytesPerPacket = 4;
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = 4;
    format.mChannelsPerFrame = 1;
    format.mBitsPerChannel = 32;
    const auto mono =
        AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &format, sizeof(format));
    std::printf("| a mono output format | %s |\n\n", mono == noErr ? "accepted" : "refused");
    AudioComponentInstanceDispose(unit);
}

/// A new instance's state, saved: what a project holds. The caller releases
/// it.
CFPropertyListRef savedState()
{
    auto* unit = create();
    CFPropertyListRef state = nullptr;
    UInt32 size = sizeof(state);
    AudioUnitGetProperty(unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, static_cast<void*>(&state),
                         &size);
    AudioComponentInstanceDispose(unit);
    return state;
}

enum class Mode : std::uint8_t
{
    realtime,
    offlineBefore, ///< kAudioUnitProperty_OfflineRender set before initialising
    offlineAfter,  ///< set after initialising, before the first render
};

struct Render
{
    std::vector<float> left;
    double initialiseMs = 0.0;
    double offlineSetMs = 0.0; ///< the host's call setting OfflineRender after initialising
    double latencySeconds = 0.0;
    double tailSeconds = 0.0;
};

Render render(CFPropertyListRef state, Mode mode, double rate)
{
    auto* unit = create();
    AudioUnitSetProperty(unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0,
                         static_cast<const void*>(&state), sizeof(state));
    AudioStreamBasicDescription format{};
    format.mSampleRate = rate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsNonInterleaved | kAudioFormatFlagIsPacked;
    format.mBytesPerPacket = 4;
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = 4;
    format.mChannelsPerFrame = 2;
    format.mBitsPerChannel = 32;
    AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &format, sizeof(format));
    UInt32 frames = 512;
    AudioUnitSetProperty(unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &frames,
                         sizeof(frames));
    UInt32 on = 1;
    if (mode == Mode::offlineBefore)
    {
        AudioUnitSetProperty(unit, kAudioUnitProperty_OfflineRender, kAudioUnitScope_Global, 0, &on, sizeof(on));
    }
    Render r;
    auto start = std::chrono::steady_clock::now();
    AudioUnitInitialize(unit);
    r.initialiseMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (mode == Mode::offlineAfter)
    {
        start = std::chrono::steady_clock::now();
        AudioUnitSetProperty(unit, kAudioUnitProperty_OfflineRender, kAudioUnitScope_Global, 0, &on, sizeof(on));
        r.offlineSetMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }
    UInt32 size = sizeof(Float64);
    AudioUnitGetProperty(unit, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &r.latencySeconds, &size);
    size = sizeof(Float64);
    AudioUnitGetProperty(unit, kAudioUnitProperty_TailTime, kAudioUnitScope_Global, 0, &r.tailSeconds, &size);

    std::vector<float> left(512);
    std::vector<float> right(512);
    AudioTimeStamp time{};
    time.mFlags = kAudioTimeStampSampleTimeValid;
    for (int block = 0; block < 32; ++block)
    {
        if (block == 0 || block == 16)
        {
            for (const UInt32 key : {48U, 55U, 60U, 64U})
            {
                MusicDeviceMIDIEvent(unit, block == 0 ? 0x90 : 0x80, key, block == 0 ? 100 : 0, 0);
            }
        }
        struct
        {
            AudioBufferList list;
            AudioBuffer second;
        } buffers{};
        buffers.list.mNumberBuffers = 2;
        buffers.list.mBuffers[0] = {.mNumberChannels = 1, .mDataByteSize = 512 * 4, .mData = left.data()};
        buffers.second = {.mNumberChannels = 1, .mDataByteSize = 512 * 4, .mData = right.data()};
        AudioUnitRenderActionFlags flags = 0;
        AudioUnitRender(unit, &flags, &time, 0, 512, &buffers.list);
        r.left.insert(r.left.end(), left.begin(), left.end());
        time.mSampleTime += 512;
    }
    AudioUnitUninitialize(unit);
    AudioComponentInstanceDispose(unit);
    return r;
}

const char* modeName(Mode m)
{
    switch (m)
    {
    case Mode::realtime:
        return "real-time";
    case Mode::offlineBefore:
        return "offline set before initialising";
    case Mode::offlineAfter:
        return "offline set after initialising";
    }
    return "";
}

void printRenders()
{
    const auto* const state = savedState();
    std::printf("### Latency, tail and offline renders\n\n"
                "| rate | how | latency (s) | tail (s) | initialise ms | OfflineRender set ms | the same as real-time "
                "| the same as offline before |\n|---|---|---|---|---|---|---|---|\n");
    for (const double rate : {44100.0, 48000.0, 96000.0})
    {
        const auto realtime = render(state, Mode::realtime, rate);
        const auto before = render(state, Mode::offlineBefore, rate);
        const auto after = render(state, Mode::offlineAfter, rate);
        for (const auto& [m, r] : {
                 std::pair{Mode::realtime, &realtime},
                 std::pair{Mode::offlineBefore, &before},
                 std::pair{Mode::offlineAfter, &after},
             })
        {
            std::printf("| %.0f | %s | %g | %g | %.2f | %.2f | %s | %s |\n", rate, modeName(m), r->latencySeconds,
                        r->tailSeconds, r->initialiseMs, r->offlineSetMs, same(r->left, realtime.left) ? "yes" : "no",
                        same(r->left, before.left) ? "yes" : "no");
        }
    }
    std::printf("\n");
    CFRelease(state);
}

int run(int argc, const char* const* argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: au_contract <bundle.component> <factory function>\n");
        return 2;
    }
    const std::string path = argv[1];
    const std::string factoryName = argv[2];
    if (!registerComponent(path, factoryName, CFSTR("Test: contract")))
    {
        return 1;
    }
    std::printf("## AU\n\n");
    printComponent(path);
    printChannels();
    printRenders();
    return 0;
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
        std::fprintf(stderr, "au_contract: an exception\n");
        return 1;
    }
}
