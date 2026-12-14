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

#include "vst3_host.hpp"

#include <array>
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace vst3_host;

namespace
{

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
