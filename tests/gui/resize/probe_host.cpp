// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 3, stage 1: the resize probe's host (docs/gui/resizing.md,
// "Through each format's wrapper"). Loads the probe's VST3 and AU (the AU
// registered in this process only) through JUCE 9.0.5's own hosting, opens
// each candidate's editor in a window, and resizes it from both sides: the
// host's window to 137 % and to twice as wide, and the plugin asking for
// 150 % through its state. Prints a row per step: the size the host shows,
// the size the editor has, and whether they agree.
//
// usage: resize_host <probe.vst3> <probe.component> <AU factory function>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace
{

// "+settle": the editor tells the wrapper its size again after a resize
// (RESIZE_PROBE_SETTLE).
const juce::StringArray modes{"transform-free", "transform-aspect", "transform-steps", "transform-steps+settle",
                              "reflow-free",    "reflow-aspect",    "reflow-steps"};

void pump(int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

struct Shown
{
    int width = 0;
    int height = 0;
    double scale = 0.0;
};

/// The probe's editor's size, which it writes into the process's
/// environment (the host's state formats wrap the plugin's own state).
Shown editorOf()
{
    Shown s;
    const char* shown = std::getenv("RESIZE_PROBE_SHOWN");
    if (shown != nullptr)
    {
        const auto parts = juce::StringArray::fromTokens(shown, " ", {});
        s.width = parts[0].getIntValue();
        s.height = parts[1].getIntValue();
        s.scale = parts[2].getDoubleValue();
    }
    return s;
}

void row(const char* format, const juce::String& mode, const char* what, const juce::Component& hostEditor)
{
    const auto e = editorOf();
    const bool agree = hostEditor.getWidth() == e.width && hostEditor.getHeight() == e.height;
    std::printf("| %s | %s | %s | %d x %d | %d x %d (%.3f) | %s |\n", format, mode.toRawUTF8(), what,
                hostEditor.getWidth(), hostEditor.getHeight(), e.width, e.height, e.scale, agree ? "yes" : "no");
    std::fflush(stdout);
}

bool registerAu(const std::string& path, const std::string& factoryName)
{
    const auto* url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(path.c_str()),
                                                              static_cast<CFIndex>(path.size()), true);
    auto* bundle = CFBundleCreate(nullptr, url);
    CFRelease(url);
    if (bundle == nullptr || !CFBundleLoadExecutable(bundle))
    {
        return false;
    }
    const auto* name = CFStringCreateWithCString(nullptr, factoryName.c_str(), kCFStringEncodingUTF8);
    auto factory = reinterpret_cast<AudioComponentFactoryFunction>(CFBundleGetFunctionPointerForName(bundle, name));
    CFRelease(name);
    if (factory == nullptr)
    {
        return false;
    }
    AudioComponentDescription desc{};
    desc.componentType = kAudioUnitType_MusicDevice;
    desc.componentSubType = 'Rszp';
    desc.componentManufacturer = 'Tprb';
    // The bundle stays loaded until the process ends: the factory is in it.
    return AudioComponentRegister(&desc, CFSTR("Probe: Resize Probe"), 0x10000, factory) != nullptr;
}

void run(juce::AudioPluginFormatManager& formats, const juce::PluginDescription& description, const char* format,
         const juce::String& mode)
{
    setenv("RESIZE_PROBE_MODE", mode.upToFirstOccurrenceOf("+", false, false).toRawUTF8(), 1);
    if (mode.endsWith("+settle"))
    {
        setenv("RESIZE_PROBE_SETTLE", "1", 1);
    }
    else
    {
        unsetenv("RESIZE_PROBE_SETTLE");
    }
    unsetenv("RESIZE_PROBE_SHOWN");
    juce::String error;
    auto instance = formats.createPluginInstance(description, 48000.0, 512, error);
    if (instance == nullptr)
    {
        std::printf("| %s | %s | cannot load: %s | | | |\n", format, mode.toRawUTF8(), error.toRawUTF8());
        return;
    }
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor(instance->createEditorAndMakeActive());
        if (editor == nullptr)
        {
            std::printf("| %s | %s | no editor | | | |\n", format, mode.toRawUTF8());
            return;
        }
        juce::DocumentWindow window("Resize probe", juce::Colours::black, 0, true);
        window.setUsingNativeTitleBar(true);
        window.setContentNonOwned(editor.get(), true);
        window.setTopLeftPosition(80, 80);
        window.setVisible(true);
        pump(500);
        row(format, mode, "opened", *editor);

        const int w = editor->getWidth();
        const int h = editor->getHeight();
        editor->setSize(juce::roundToInt(w * 1.37), juce::roundToInt(h * 1.37));
        pump(500);
        row(format, mode, "the host asks for 137 %", *editor);

        editor->setSize(w * 2, h);
        pump(500);
        row(format, mode, "the host asks for 200 % x 100 %", *editor);

        setenv("RESIZE_PROBE_REQUEST", "1.5", 1);
        pump(500);
        row(format, mode, "the plugin asks for 150 %", *editor);

        window.clearContentComponent();
        instance->editorBeingDeleted(editor.get());
    }
    instance = nullptr;
    pump(100);
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc < 4)
    {
        std::fprintf(stderr, "usage: resize_host <probe.vst3> <probe.component> <AU factory function>\n");
        return 2;
    }
    const juce::ScopedJuceInitialiser_GUI gui;
    juce::AudioPluginFormatManager formats;
    formats.addFormat(std::make_unique<juce::VST3PluginFormat>());
    formats.addFormat(std::make_unique<juce::AudioUnitPluginFormat>());

    std::printf("| Format | Candidate | Step | The host shows | The editor has (scale) | Agree |\n"
                "|---|---|---|---|---|---|\n");

    juce::OwnedArray<juce::PluginDescription> found;
    juce::VST3PluginFormat vst3;
    vst3.findAllTypesForFile(found, argv[1]);
    if (found.isEmpty())
    {
        std::fprintf(stderr, "no VST3 in %s\n", argv[1]);
        return 1;
    }
    for (const auto& m : modes)
    {
        run(formats, *found[0], "VST3", m);
    }

    if (!registerAu(argv[2], argv[3]))
    {
        std::fprintf(stderr, "cannot register the AU in %s\n", argv[2]);
        return 1;
    }
    found.clear();
    juce::AudioUnitPluginFormat au;
    au.findAllTypesForFile(found, "AudioUnit:Synths/aumu,Rszp,Tprb");
    if (found.isEmpty())
    {
        std::fprintf(stderr, "the AU registered, but JUCE doesn't find it\n");
        return 1;
    }
    for (const auto& m : modes)
    {
        run(formats, *found[0], "AU", m);
    }
    return 0;
}
