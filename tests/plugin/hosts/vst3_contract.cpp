// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The plugin's contract as a VST3 host reads it (M1.12 task 1, stage 1;
// docs/plugin/host-contract.md): the class's category and version, the buses
// and the arrangements it accepts, the latency and the tail it reports, and
// what an offline render does: set up offline before activation, only flagged
// offline in the process data, or switched to offline between two
// activations, each against a real-time render of the same saved state.
// Prints Markdown tables; changes nothing. Never prints the class ID, which
// JUCE derives from the identity codes.
//
// usage: vst3_contract <bundle.vst3>

// The host defines the interfaces' IDs: the SDK's way is to compile
// funknown.cpp with INIT_CLASS_IID.
#define INIT_CLASS_IID
#include <pluginterfaces/base/funknown.cpp> // NOLINT(bugprone-suspicious-include)

#include "vst3_host.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace vst3_host;

namespace
{

/// The audio class's extended info, if the factory gives it.
void printClass(IPluginFactory* factory)
{
    std::printf("### The class\n\n| what | value |\n|---|---|\n");
    IPluginFactory2* f2 = nullptr;
    if (factory->queryInterface(IPluginFactory2::iid, reinterpret_cast<void**>(&f2)) != kResultOk || f2 == nullptr)
    {
        std::printf("| PClassInfo2 | not given |\n\n");
        return;
    }
    for (int32 i = 0; i < f2->countClasses(); ++i)
    {
        PClassInfo2 info{};
        f2->getClassInfo2(i, &info);
        std::printf("| class %d category | %s |\n", static_cast<int>(i), info.category);
        std::printf("| class %d name | %s |\n", static_cast<int>(i), info.name);
        std::printf("| class %d subCategories | %s |\n", static_cast<int>(i), info.subCategories);
        std::printf("| class %d vendor | %s |\n", static_cast<int>(i), info.vendor);
        std::printf("| class %d version | %s |\n", static_cast<int>(i), info.version);
        std::printf("| class %d SDK | %s |\n", static_cast<int>(i), info.sdkVersion);
    }
    std::printf("\n");
    f2->release();
}

IAudioProcessor* processorOf(IComponent* component)
{
    IAudioProcessor* processor = nullptr;
    component->queryInterface(IAudioProcessor::iid, reinterpret_cast<void**>(&processor));
    return processor;
}

void printBuses(IPluginFactory* factory)
{
    std::printf("### The buses\n\n| bus | count | first's name | channels | default active |\n|---|---|---|---|---|\n");
    auto* component = create(factory);
    struct Kind
    {
        const char* name;
        MediaType type;
        BusDirection direction;
    };
    for (const Kind k : {
             Kind{.name = "audio in", .type = kAudio, .direction = kInput},
             Kind{.name = "audio out", .type = kAudio, .direction = kOutput},
             Kind{.name = "events in", .type = kEvent, .direction = kInput},
             Kind{.name = "events out", .type = kEvent, .direction = kOutput},
         })
    {
        const auto count = component->getBusCount(k.type, k.direction);
        if (count == 0)
        {
            std::printf("| %s | 0 | | | |\n", k.name);
            continue;
        }
        BusInfo info{};
        component->getBusInfo(k.type, k.direction, 0, info);
        std::string name;
        for (const auto c : info.name)
        {
            if (c == 0)
            {
                break;
            }
            name.push_back(static_cast<char>(c));
        }
        std::printf("| %s | %d | %s | %d | %s |\n", k.name, static_cast<int>(count), name.c_str(),
                    static_cast<int>(info.channelCount), (info.flags & BusInfo::kDefaultActive) != 0 ? "yes" : "no");
    }
    std::printf("\n### The arrangements it accepts\n\n| inputs | outputs | setBusArrangements | output it keeps |\n"
                "|---|---|---|---|\n");
    auto* processor = processorOf(component);
    struct Try
    {
        const char* inputs;
        const char* outputs;
        std::vector<SpeakerArrangement> in;
        std::vector<SpeakerArrangement> out;
    };
    const std::vector<Try> tries{
        {.inputs = "none", .outputs = "stereo", .in = {}, .out = {SpeakerArr::kStereo}},
        {.inputs = "none", .outputs = "mono", .in = {}, .out = {SpeakerArr::kMono}},
        {.inputs = "none", .outputs = "5.1", .in = {}, .out = {SpeakerArr::k51}},
        {.inputs = "stereo", .outputs = "stereo", .in = {SpeakerArr::kStereo}, .out = {SpeakerArr::kStereo}},
        {.inputs = "none", .outputs = "none", .in = {}, .out = {}},
    };
    for (const auto& t : tries)
    {
        auto in = t.in;
        auto out = t.out;
        const auto result =
            processor->setBusArrangements(in.empty() ? nullptr : in.data(), static_cast<int32>(in.size()),
                                          out.empty() ? nullptr : out.data(), static_cast<int32>(out.size()));
        SpeakerArrangement kept = 0;
        processor->getBusArrangement(kOutput, 0, kept);
        std::printf("| %s | %s | %s | %d channels |\n", t.inputs, t.outputs,
                    result == kResultOk ? "accepted" : "refused", std::popcount(kept));
    }
    std::printf("\n");
    processor->release();
    destroy(component);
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

/// How an offline render is asked for.
enum class Mode : std::uint8_t
{
    realtime,    ///< set up and processed real-time
    offline,     ///< set up offline before activation, processed offline
    flaggedOnly, ///< set up real-time, each process() flagged offline
    switched,    ///< activated real-time, deactivated, set up offline, activated
};

struct Render
{
    std::vector<float> left;
    double activateMs = 0.0; ///< the last setActive(true)
    uint32 latency = 0;
    uint32 tail = 0;
};

Render render(IPluginFactory* factory, const std::vector<char>& state, Mode mode, double rate)
{
    auto* component = create(factory);
    Stream stream;
    stream.bytes = state;
    component->setState(&stream);
    auto* processor = processorOf(component);
    SpeakerArrangement stereo = SpeakerArr::kStereo;
    processor->setBusArrangements(nullptr, 0, &stereo, 1);
    component->activateBus(kAudio, kOutput, 0, true);
    component->activateBus(kEvent, kInput, 0, true);
    const auto setUp = [&](ProcessModes m)
    {
        ProcessSetup setup{
            .processMode = m,
            .symbolicSampleSize = kSample32,
            .maxSamplesPerBlock = 512,
            .sampleRate = rate,
        };
        processor->setupProcessing(setup);
    };
    Render r;
    const auto activate = [&]
    {
        const auto start = std::chrono::steady_clock::now();
        component->setActive(true);
        r.activateMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    if (mode == Mode::switched)
    {
        setUp(kRealtime);
        activate();
        component->setActive(false);
    }
    setUp(mode == Mode::offline || mode == Mode::switched ? kOffline : kRealtime);
    activate();
    processor->setProcessing(true);
    r.latency = processor->getLatencySamples();
    r.tail = processor->getTailSamples();

    std::vector<float> left(512);
    std::vector<float> right(512);
    std::array<float*, 2> channels{left.data(), right.data()};
    AudioBusBuffers out{};
    out.numChannels = 2;
    out.channelBuffers32 = channels.data();
    for (int block = 0; block < 32; ++block)
    {
        Events events;
        if (block == 0 || block == 16)
        {
            for (const int16 key : {int16{48}, int16{55}, int16{60}, int16{64}})
            {
                Event e{};
                e.type = block == 0 ? Event::kNoteOnEvent : Event::kNoteOffEvent;
                e.sampleOffset = 0;
                if (block == 0)
                {
                    e.noteOn.pitch = key;
                    e.noteOn.velocity = 0.8f;
                    e.noteOn.noteId = -1;
                }
                else
                {
                    e.noteOff.pitch = key;
                    e.noteOff.velocity = 0.0f;
                    e.noteOff.noteId = -1;
                }
                events.events.push_back(e);
            }
        }
        Changes changes;
        ProcessData data{};
        data.processMode = mode == Mode::realtime ? kRealtime : kOffline;
        data.symbolicSampleSize = kSample32;
        data.numSamples = 512;
        data.numOutputs = 1;
        data.outputs = &out;
        data.inputEvents = &events;
        data.inputParameterChanges = &changes;
        processor->process(data);
        r.left.insert(r.left.end(), left.begin(), left.end());
    }
    processor->setProcessing(false);
    component->setActive(false);
    processor->release();
    destroy(component);
    return r;
}

const char* modeName(Mode m)
{
    switch (m)
    {
    case Mode::realtime:
        return "real-time";
    case Mode::offline:
        return "set up offline";
    case Mode::flaggedOnly:
        return "flagged offline in process() only";
    case Mode::switched:
        return "real-time, then set up offline";
    }
    return "";
}

void printRenders(IPluginFactory* factory)
{
    const auto state = savedState(factory);
    std::printf("### Latency, tail and offline renders\n\n"
                "| rate | how | latency (samples) | tail (samples) | setActive(true) ms | the same as real-time | the "
                "same as set up offline |\n|---|---|---|---|---|---|---|\n");
    for (const double rate : {44100.0, 48000.0, 96000.0})
    {
        const auto realtime = render(factory, state, Mode::realtime, rate);
        const auto offline = render(factory, state, Mode::offline, rate);
        for (const Mode m : {Mode::realtime, Mode::offline, Mode::flaggedOnly, Mode::switched})
        {
            auto r = realtime;
            if (m == Mode::offline)
            {
                r = offline;
            }
            else if (m != Mode::realtime)
            {
                r = render(factory, state, m, rate);
            }
            std::printf("| %.0f | %s | %u | %u | %.2f | %s | %s |\n", rate, modeName(m),
                        static_cast<unsigned>(r.latency), static_cast<unsigned>(r.tail), r.activateMs,
                        same(r.left, realtime.left) ? "yes" : "no", same(r.left, offline.left) ? "yes" : "no");
        }
    }
    std::printf("\n");
}

int run(int argc, const char* const* argv)
{
    if (argc != 2)
    {
        std::fprintf(stderr, "usage: vst3_contract <bundle.vst3>\n");
        return 2;
    }
    auto* factory = loadFactory(std::filesystem::path{argv[1]});
    if (factory == nullptr)
    {
        std::fprintf(stderr, "cannot load %s\n", argv[1]);
        return 1;
    }
    std::printf("## VST3\n\n");
    printClass(factory);
    printBuses(factory);
    printRenders(factory);
    factory->release();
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
        std::fprintf(stderr, "vst3_contract: an exception\n");
        return 1;
    }
}
