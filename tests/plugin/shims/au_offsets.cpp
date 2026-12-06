// A minimal AU host: does a parameter change at a buffer offset reach the
// plugin's output at that sample? Registers the component's factory
// in-process under a made-up description, renders the init patch holding a
// chord in blocks of 512, and in block 10 moves Main Volume from 1 to 0.3 at
// `offset`: by AudioUnitSetParameter with the offset ("set"), by an immediate
// scheduled event ("immediate"), or by a ramped scheduled event over 64
// frames ("ramp"). Prints the first sample where the output differs from the
// same render without the change, counted from the block's start.
//
// usage: au_offsets <bundle.component> <factory name> <offset> <set|immediate|ramp>

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{

AudioUnitParameterID juceId(const char* id)
{
    UInt32 h = 0;
    for (const char* c = id; *c != 0; ++c)
    {
        h = (31U * h) + static_cast<UInt32>(static_cast<unsigned char>(*c));
    }
    return h & 0x7fffffffU;
}

AudioComponentDescription description()
{
    AudioComponentDescription d{};
    d.componentType = kAudioUnitType_MusicDevice;
    d.componentSubType = 'Tsub';
    d.componentManufacturer = 'Tman';
    return d;
}

std::vector<float> render(int offset, const std::string& mode, bool change)
{
    auto desc = description();
    AudioComponent component = AudioComponentFindNext(nullptr, &desc);
    AudioUnit unit = nullptr;
    if (component == nullptr || AudioComponentInstanceNew(component, &unit) != noErr)
    {
        std::fprintf(stderr, "cannot instantiate\n");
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
            for (UInt32 key : {48U, 55U, 60U, 64U})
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
                AudioUnitParameterEvent e{};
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
        buffers.list.mBuffers[0] = {1, 512 * 4, left.data()};
        buffers.second = {1, 512 * 4, right.data()};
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

} // namespace

int main(int argc, char** argv)
{
    if (argc < 5)
    {
        return 2;
    }
    const std::string path = argv[1];
    const std::string factoryName = argv[2];
    const int offset = std::atoi(argv[3]);
    const std::string mode = argv[4];
    auto* url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(path.c_str()),
                                                        static_cast<CFIndex>(path.size()), true);
    auto* bundle = CFBundleCreate(nullptr, url);
    if (bundle == nullptr || !CFBundleLoadExecutable(bundle))
    {
        std::fprintf(stderr, "cannot load %s\n", path.c_str());
        return 1;
    }
    auto* name = CFStringCreateWithCString(nullptr, factoryName.c_str(), kCFStringEncodingUTF8);
    auto factory = reinterpret_cast<AudioComponentFactoryFunction>(CFBundleGetFunctionPointerForName(bundle, name));
    if (factory == nullptr)
    {
        std::fprintf(stderr, "no factory %s\n", factoryName.c_str());
        return 1;
    }
    const auto desc = description();
    AudioComponentRegister(&desc, CFSTR("Test: Brutalis"), 1, factory);

    const auto plain = render(offset, mode, false);
    const auto again = render(offset, mode, false);
    const auto moved = render(offset, mode, true);
    int first = -1;
    for (size_t i = 0; i < plain.size(); ++i)
    {
        if (plain[i] != moved[i])
        {
            first = static_cast<int>(i) - (10 * 512);
            break;
        }
    }
    std::printf("%s at offset %d of block 10: output first moves at offset %d (renders repeatable: %s)\n", mode.c_str(),
                offset, first, plain == again ? "yes" : "no");
    return 0;
}
