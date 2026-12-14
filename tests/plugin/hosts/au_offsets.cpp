// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// A minimal AU host (docs/interop/host-bridge.md#as-built; CTest, label
// "offsets"): does a parameter change at a buffer offset reach the plugin's
// output at that sample? Registers the component's factory in-process under a
// made-up description (nothing is installed), renders the init patch holding
// a chord in blocks of 512, and in block 10 moves Main Volume from 1 to 0.3:
// by AudioUnitSetParameter with an offset ("set"), by an immediate scheduled
// event ("immediate"), or by a ramped scheduled event over 64 frames from the
// offset ("ramp"). A set or an immediate event must first move the output at
// its offset (0 or 200); a ramp at its first value along the line, on the
// plugin's 32-sample grid counted from its start (block 10 starts at 5120,
// so a ramp from 200 first moves at 224). The same render twice must be the
// same. Each render is a new instance given the same saved state
// (kAudioUnitProperty_ClassInfo), as a reopened project gives it
// (docs/interop/session-state.md#as-built): the state holds the engine's
// seed, so the drift is the same in every render.
//
// usage: au_offsets <bundle.component> <factory function>

#include "au_host.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace au_host;

namespace
{

/// A new instance's state, saved: what a project holds. The caller releases
/// it.
CFPropertyListRef savedState()
{
    auto* unit = create();
    CFPropertyListRef state = nullptr;
    UInt32 size = sizeof(state);
    if (AudioUnitGetProperty(unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, static_cast<void*>(&state),
                             &size) != noErr ||
        state == nullptr)
    {
        std::fprintf(stderr, "cannot save the state\n");
        std::exit(1);
    }
    AudioComponentInstanceDispose(unit);
    return state;
}

std::vector<float> render(CFPropertyListRef state, int offset, const std::string& mode, bool change)
{
    auto* unit = create();
    if (AudioUnitSetProperty(unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0,
                             static_cast<const void*>(&state), sizeof(state)) != noErr)
    {
        std::fprintf(stderr, "cannot restore the state\n");
        std::exit(1);
    }
    AudioStreamBasicDescription format{};
    format.mSampleRate = 48000.0;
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
    if (AudioUnitInitialize(unit) != noErr)
    {
        std::fprintf(stderr, "cannot initialise\n");
        std::exit(1);
    }

    const auto volume = juceId("main.volume");
    std::vector<float> left(512);
    std::vector<float> right(512);
    std::vector<float> rendered;
    AudioTimeStamp time{};
    time.mFlags = kAudioTimeStampSampleTimeValid;
    for (int block = 0; block < 16; ++block)
    {
        if (block == 0)
        {
            for (const UInt32 key : {48U, 55U, 60U, 64U})
            {
                MusicDeviceMIDIEvent(unit, 0x90, key, 100, 0);
            }
        }
        if (change && block == 10)
        {
            if (mode == "set")
            {
                AudioUnitSetParameter(unit, volume, kAudioUnitScope_Global, 0, 0.3f, static_cast<UInt32>(offset));
            }
            else
            {
                AudioUnitParameterEvent e{.eventType = kParameterEvent_Immediate};
                e.scope = kAudioUnitScope_Global;
                e.element = 0;
                e.parameter = volume;
                if (mode == "immediate")
                {
                    e.eventType = kParameterEvent_Immediate;
                    e.eventValues.immediate.bufferOffset = static_cast<UInt32>(offset);
                    e.eventValues.immediate.value = 0.3f;
                }
                else
                {
                    e.eventType = kParameterEvent_Ramped;
                    e.eventValues.ramp.startBufferOffset = offset;
                    e.eventValues.ramp.durationInFrames = 64;
                    e.eventValues.ramp.startValue = 1.0f;
                    e.eventValues.ramp.endValue = 0.3f;
                }
                AudioUnitScheduleParameters(unit, &e, 1);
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
        if (AudioUnitRender(unit, &flags, &time, 0, 512, &buffers.list) != noErr)
        {
            std::fprintf(stderr, "render failed\n");
            std::exit(1);
        }
        rendered.insert(rendered.end(), left.begin(), left.end());
        time.mSampleTime += 512;
    }
    AudioUnitUninitialize(unit);
    AudioComponentInstanceDispose(unit);
    return rendered;
}

int run(int argc, const char* const* argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: au_offsets <bundle.component> <factory function>\n");
        return 2;
    }
    const std::string path = argv[1];
    const std::string factoryName = argv[2];
    if (!registerComponent(path, factoryName, CFSTR("Test: offsets")))
    {
        return 1;
    }

    struct Case
    {
        const char* mode;
        int offset;
        int expected;
    };
    const auto* const state = savedState();
    int failures = 0;
    const std::vector<Case> cases{
        {.mode = "set", .offset = 0, .expected = 0},       {.mode = "set", .offset = 200, .expected = 200},
        {.mode = "immediate", .offset = 0, .expected = 0}, {.mode = "immediate", .offset = 200, .expected = 200},
        {.mode = "ramp", .offset = 200, .expected = 224},
    };
    for (const Case& c : cases)
    {
        const auto plain = render(state, c.offset, c.mode, false);
        const auto again = render(state, c.offset, c.mode, false);
        const auto moved = render(state, c.offset, c.mode, true);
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
        const bool pass = repeatable && first == c.expected;
        failures += pass ? 0 : 1;
        std::printf("%s: %s at offset %d of block 10 first moves the output at offset %d, expected %d (renders "
                    "repeatable: %s)\n",
                    pass ? "pass" : "FAIL", c.mode, c.offset, first, c.expected, repeatable ? "yes" : "no");
    }
    CFRelease(state);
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
        std::fprintf(stderr, "au_offsets: an exception\n");
        return 1;
    }
}
