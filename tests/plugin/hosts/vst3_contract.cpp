// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The plugin's contract as a VST3 host reads it (M1.12 task 1; stage 1's
// probe, stage 2's checks: docs/plugin/host-contract.md#as-built): the
// class's category and version, the buses and the arrangements it accepts,
// the latency and the tail it reports (and the tail following the patch),
// and what an offline render does: set up offline before activation, only
// flagged offline in the process data, or switched to offline between two
// activations, each against a real-time render of the same saved state.
// Prints Markdown tables and a line per check; fails if any check does.
// Changes nothing. Never prints the class ID, which JUCE derives from the
// identity codes. CTest: "contract:VST3".
//
// usage: vst3_contract <bundle.vst3> <version>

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
#include <utility>
#include <vector>

using namespace vst3_host;

namespace
{

/// The checks' results: a line for each, and how many failed.
struct Checks
{
    int failed = 0;
    void operator()(bool ok, const std::string& what)
    {
        std::printf("- %s: %s\n", ok ? "ok" : "FAILED", what.c_str());
        failed += ok ? 0 : 1;
    }
};

/// The reverb's measured time to -120 dBFS at Size 10, fully wet
/// (docs/plugin/host-contract.md, table 3): what a tail must cover there.
constexpr double reverbSize10Seconds = 18.4;

/// The audio class's extended info, if the factory gives it.
void printClass(IPluginFactory* factory, const std::string& version, Checks& check)
{
    std::printf("### The class\n\n| what | value |\n|---|---|\n");
    IPluginFactory2* f2 = nullptr;
    if (factory->queryInterface(IPluginFactory2::iid, reinterpret_cast<void**>(&f2)) != kResultOk || f2 == nullptr)
    {
        std::printf("| PClassInfo2 | not given |\n\n");
        check(false, "the factory gives PClassInfo2");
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
    check(f2->countClasses() >= 1, "a class");
    PClassInfo2 info{};
    f2->getClassInfo2(0, &info);
    check(std::string{info.category} == kVstAudioEffectClass, "the first class is the audio module");
    check(std::string{info.name} == "Brutalis", "named Brutalis");
    check(std::string{info.vendor} == "Anoesis Audio", "by Anoesis Audio");
    check(std::string{info.subCategories} == "Instrument|Synth", "filed as Instrument|Synth");
    check(std::string{info.version} == version, "the project's version, " + version);
    std::printf("\n");
    f2->release();
}

IAudioProcessor* processorOf(IComponent* component)
{
    IAudioProcessor* processor = nullptr;
    component->queryInterface(IAudioProcessor::iid, reinterpret_cast<void**>(&processor));
    return processor;
}

void printBuses(IPluginFactory* factory, Checks& check)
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
    check(component->getBusCount(kAudio, kInput) == 0, "no audio input");
    check(component->getBusCount(kAudio, kOutput) == 1, "one audio output");
    check(component->getBusCount(kEvent, kInput) == 1, "one event input");
    BusInfo output{};
    component->getBusInfo(kAudio, kOutput, 0, output);
    check(output.channelCount == 2, "the output stereo");
    std::printf("\n### The arrangements it accepts\n\n| inputs | outputs | setBusArrangements | output it keeps |\n"
                "|---|---|---|---|\n");
    auto* processor = processorOf(component);
    struct Try
    {
        const char* inputs;
        const char* outputs;
        std::vector<SpeakerArrangement> in;
        std::vector<SpeakerArrangement> out;
        bool accepted = false; ///< as decided: a stereo output and nothing else
    };
    const std::vector<Try> tries{
        {.inputs = "none", .outputs = "stereo", .in = {}, .out = {SpeakerArr::kStereo}, .accepted = true},
        {.inputs = "none", .outputs = "mono", .in = {}, .out = {SpeakerArr::kMono}},
        {.inputs = "none", .outputs = "5.1", .in = {}, .out = {SpeakerArr::k51}},
        {.inputs = "stereo", .outputs = "stereo", .in = {SpeakerArr::kStereo}, .out = {SpeakerArr::kStereo}},
        {.inputs = "none", .outputs = "none", .in = {}, .out = {}},
    };
    std::vector<std::pair<bool, std::string>> rows;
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
        rows.emplace_back((result == kResultOk) == t.accepted, std::string{t.inputs} + " in, " + t.outputs + " out " +
                                                                   (t.accepted ? "accepted" : "refused"));
    }
    std::printf("\n");
    for (const auto& [ok, what] : rows)
    {
        check(ok, what);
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

/// The tail reported after one block that turns the reverb on at Size 10,
/// fully wet, as a host's automation would: the patch's own, asked again.
uint32 tailWithReverb(IPluginFactory* factory, const std::vector<char>& state, double rate)
{
    auto* component = create(factory);
    Stream stream;
    stream.bytes = state;
    component->setState(&stream);
    auto* processor = processorOf(component);
    SpeakerArrangement stereo = SpeakerArr::kStereo;
    processor->setBusArrangements(nullptr, 0, &stereo, 1);
    component->activateBus(kAudio, kOutput, 0, true);
    ProcessSetup setup{
        .processMode = kRealtime,
        .symbolicSampleSize = kSample32,
        .maxSamplesPerBlock = 512,
        .sampleRate = rate,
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
    std::array<Queue, 3> queues{};
    Changes changes;
    for (std::size_t i = 0; const auto* id : {"fx.reverb.on", "fx.reverb.size", "fx.reverb.mix"})
    {
        queues[i].id = juceId(id);
        queues[i].points.emplace_back(0, 1.0);
        changes.queues.push_back(&queues[i]);
        ++i;
    }
    Events events;
    ProcessData data{};
    data.processMode = kRealtime;
    data.symbolicSampleSize = kSample32;
    data.numSamples = 512;
    data.numOutputs = 1;
    data.outputs = &out;
    data.inputEvents = &events;
    data.inputParameterChanges = &changes;
    processor->process(data);
    const auto tail = processor->getTailSamples();
    processor->setProcessing(false);
    component->setActive(false);
    processor->release();
    destroy(component);
    return tail;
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

void printRenders(IPluginFactory* factory, Checks& check)
{
    const auto state = savedState(factory);
    std::printf("### Latency, tail and offline renders\n\n"
                "| rate | how | latency (samples) | tail (samples) | setActive(true) ms | the same as real-time | the "
                "same as set up offline |\n|---|---|---|---|---|---|---|\n");
    std::vector<std::pair<bool, std::string>> rows;
    for (const double rate : {44100.0, 48000.0, 96000.0})
    {
        const auto realtime = render(factory, state, Mode::realtime, rate);
        const auto offline = render(factory, state, Mode::offline, rate);
        const auto at = std::to_string(static_cast<int>(rate)) + " Hz";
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
            rows.emplace_back(r.latency == 0, std::string{"latency 0, "} + modeName(m) + ", " + at);
            rows.emplace_back(r.tail > 0 && r.tail != kInfiniteTail,
                              std::string{"a tail, finite, "} + modeName(m) + ", " + at);
            // As built: the factor follows the mode set up before activation;
            // a flag in the process data alone leaves it real-time.
            const bool offlineFactor = m == Mode::offline || m == Mode::switched;
            rows.emplace_back(same(r.left, offlineFactor ? offline.left : realtime.left),
                              std::string{modeName(m)} + " renders as " +
                                  (offlineFactor ? "set up offline" : "real-time") + ", " + at);
        }
        rows.emplace_back(!same(offline.left, realtime.left),
                          "offline differs from real-time (the render factor), " + at);
        const auto tail = tailWithReverb(factory, state, rate);
        rows.emplace_back(static_cast<double>(tail) >= reverbSize10Seconds * rate,
                          "the tail follows the patch: the reverb at Size 10 covered, " + at);
    }
    std::printf("\n");
    for (const auto& [ok, what] : rows)
    {
        check(ok, what);
    }
    std::printf("\n");
}

int run(int argc, const char* const* argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: vst3_contract <bundle.vst3> <version>\n");
        return 2;
    }
    auto* factory = loadFactory(std::filesystem::path{argv[1]});
    if (factory == nullptr)
    {
        std::fprintf(stderr, "cannot load %s\n", argv[1]);
        return 1;
    }
    Checks check;
    std::printf("## VST3\n\n");
    printClass(factory, argv[2], check);
    printBuses(factory, check);
    printRenders(factory, check);
    factory->release();
    std::printf("%d failed\n", check.failed);
    return check.failed == 0 ? 0 : 1;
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
