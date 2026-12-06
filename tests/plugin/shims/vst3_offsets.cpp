// A minimal VST3 host: does a parameter jump at a sample offset reach the
// plugin's output at that sample? Renders the init patch holding a chord, in
// blocks of 512; in block 10 Main Volume jumps from 1 to 0.3 at `offset`, as
// VST3 sends a jump (the old value at offset - 1, the new at offset). Prints
// the first sample where the output differs from the same render without the
// jump, counted from the block's start.
//
// usage: vst3_offsets <bundle.vst3> <offset>

#define INIT_CLASS_IID
#include "pluginterfaces/base/funknown.cpp"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <CoreFoundation/CoreFoundation.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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
    tresult PLUGIN_API queryInterface(const TUID, void** obj) override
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
    tresult PLUGIN_API addPoint(int32, ParamValue, int32&) override
    {
        return kResultFalse;
    }
};

struct Changes final : IParameterChanges
{
    std::vector<Queue*> queues;
    tresult PLUGIN_API queryInterface(const TUID, void** obj) override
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
    IParamValueQueue* PLUGIN_API addParameterData(const ParamID&, int32&) override
    {
        return nullptr;
    }
};

struct Events final : IEventList
{
    std::vector<Event> events;
    tresult PLUGIN_API queryInterface(const TUID, void** obj) override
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
    tresult PLUGIN_API addEvent(Event&) override
    {
        return kResultFalse;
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

using EntryFn = bool (*)(CFBundleRef);
using FactoryFn = IPluginFactory* (*)();

std::vector<float> render(IPluginFactory* factory, int offset, bool jump)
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
    IAudioProcessor* processor = nullptr;
    component->queryInterface(IAudioProcessor::iid, reinterpret_cast<void**>(&processor));
    SpeakerArrangement stereo = SpeakerArr::kStereo;
    processor->setBusArrangements(nullptr, 0, &stereo, 1);
    component->activateBus(kAudio, kOutput, 0, true);
    component->activateBus(kEvent, kInput, 0, true);
    ProcessSetup setup{kRealtime, kSample32, 512, 48000.0};
    processor->setupProcessing(setup);
    component->setActive(true);
    processor->setProcessing(true);

    std::vector<float> left(512);
    std::vector<float> right(512);
    float* channels[2] = {left.data(), right.data()};
    AudioBusBuffers out{};
    out.numChannels = 2;
    out.channelBuffers32 = channels;
    std::vector<float> rendered;
    Queue volume;
    volume.id = juceId("main.volume");
    for (int block = 0; block < 16; ++block)
    {
        Events events;
        if (block == 0)
        {
            for (int16 key : {48, 55, 60, 64})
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
    component->terminate();
    component->release();
    return rendered;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        return 2;
    }
    const std::string path = std::string{argv[1]};
    const int offset = std::atoi(argv[2]);
    auto* url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(path.c_str()),
                                                        static_cast<CFIndex>(path.size()), true);
    auto* bundle = CFBundleCreate(nullptr, url);
    if (bundle == nullptr || !CFBundleLoadExecutable(bundle))
    {
        std::fprintf(stderr, "cannot load %s\n", path.c_str());
        return 1;
    }
    auto entry = reinterpret_cast<EntryFn>(CFBundleGetFunctionPointerForName(bundle, CFSTR("bundleEntry")));
    auto getFactory = reinterpret_cast<FactoryFn>(CFBundleGetFunctionPointerForName(bundle, CFSTR("GetPluginFactory")));
    entry(bundle);
    auto* factory = getFactory();

    const auto plain = render(factory, offset, false);
    const auto again = render(factory, offset, false);
    const auto moved = render(factory, offset, true);
    int first = -1;
    for (size_t i = 0; i < plain.size(); ++i)
    {
        if (plain[i] != moved[i])
        {
            first = static_cast<int>(i) - (10 * 512);
            break;
        }
    }
    bool repeatable = plain == again;
    std::printf("jump at offset %d of block 10: output first moves at offset %d (renders repeatable: %s)\n", offset,
                first, repeatable ? "yes" : "no");
    factory->release();
    return 0;
}
