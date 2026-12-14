// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 3, stage 1: the resize probe's plugin (docs/gui/resizing.md).
// A silent synth whose editor is the toy design in a resizable frame
// (tests/gui/resize_candidates.hpp), with JUCE's corner and a constrainer of
// the candidate's sizing. The candidate comes from RESIZE_PROBE_MODE
// ("transform-free", "transform-aspect", "transform-steps", "reflow-...").
// The host and the plugin share a process, so they talk through its
// environment (the host's own state formats wrap a plugin's state): the
// editor writes RESIZE_PROBE_SHOWN ("width height scale") whenever it meets a
// size, and takes a scale from RESIZE_PROBE_REQUEST on its tick, as a size
// menu or a restored session would ask for one. With RESIZE_PROBE_SCRIPT set, the editor
// drives itself (for the Standalone): it asks for 150 %, has its window
// dragged and its corner dragged, prints what each gave, and quits.

#include "resize_candidates.hpp"

#include <anoesis_gui/anoesis_gui.hpp>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>

namespace
{

namespace gr = anoesis::test::gui_resize;
namespace toy = anoesis::test::gui_toy;

constexpr juce::Point<int> design{gr::ToyDesign::width, gr::ToyDesign::height};

struct Mode
{
    gr::Scaling scaling = gr::Scaling::transform;
    gr::Sizing sizing = gr::Sizing::aspect;
    juce::String name = "transform-aspect";
};

Mode modeFromEnvironment()
{
    const auto text = juce::SystemStats::getEnvironmentVariable("RESIZE_PROBE_MODE", "transform-aspect");
    Mode m;
    m.name = text;
    m.scaling = text.startsWith("reflow") ? gr::Scaling::reflow : gr::Scaling::transform;
    if (text.endsWith("free"))
    {
        m.sizing = gr::Sizing::free;
    }
    else if (text.endsWith("steps"))
    {
        m.sizing = gr::Sizing::steps;
    }
    return m;
}

class ProbeProcessor final : public juce::AudioProcessor
{
public:
    ProbeProcessor()
        : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
    {
    }

    void prepareToPlay(double /*rate*/, int /*block*/) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midi*/) override
    {
        buffer.clear();
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override
    {
        return true;
    }

    const juce::String getName() const override
    {
        return "Resize Probe";
    }
    bool acceptsMidi() const override
    {
        return true;
    }
    bool producesMidi() const override
    {
        return false;
    }
    double getTailLengthSeconds() const override
    {
        return 0.0;
    }
    int getNumPrograms() override
    {
        return 1;
    }
    int getCurrentProgram() override
    {
        return 0;
    }
    void setCurrentProgram(int /*index*/) override {}
    const juce::String getProgramName(int /*index*/) override
    {
        return {};
    }
    void changeProgramName(int /*index*/, const juce::String& /*name*/) override {}

    void getStateInformation(juce::MemoryBlock& /*dest*/) override {}
    void setStateInformation(const void* /*data*/, int /*size*/) override {}
};

/// The editor's size, as it last met one, for the host.
void report(int w, int h, float s)
{
    const auto text = juce::String(w) + " " + juce::String(h) + " " + juce::String(s, 3);
    setenv("RESIZE_PROBE_SHOWN", text.toRawUTF8(), 1);
}

/// A scale the host asked for, once.
std::optional<float> takeRequest()
{
    const char* asked = std::getenv("RESIZE_PROBE_REQUEST");
    if (asked == nullptr || *asked == '\0')
    {
        return std::nullopt;
    }
    const float s = juce::String(asked).getFloatValue();
    unsetenv("RESIZE_PROBE_REQUEST");
    if (s <= 0.0f)
    {
        return std::nullopt;
    }
    return s;
}
class ProbeEditor final : public juce::AudioProcessorEditor
{
public:
    ProbeEditor(ProbeProcessor& p, const Mode& m)
        : juce::AudioProcessorEditor(p),
          mode(m),
          theme(toy::toyTheme()),
          frame(rows, theme, m.scaling, gr::Sizing::free, wide()),
          sizes(design, m.sizing, {}),
          scripted(juce::SystemStats::getEnvironmentVariable("RESIZE_PROBE_SCRIPT", {}).isNotEmpty()),
          settle(juce::SystemStats::getEnvironmentVariable("RESIZE_PROBE_SETTLE", {}).isNotEmpty()),
          timer([this] { tick(); })
    {
        addAndMakeVisible(frame);
        setConstrainer(&sizes);
        setResizable(true, true);
        setSize(design.x, design.y);
        timer.startTimerHz(30);
    }
    ~ProbeEditor() override
    {
        timer.stopTimer();
    }
    ProbeEditor(const ProbeEditor&) = delete;
    ProbeEditor& operator=(const ProbeEditor&) = delete;
    ProbeEditor(ProbeEditor&&) = delete;
    ProbeEditor& operator=(ProbeEditor&&) = delete;

    void resized() override
    {
        frame.setBounds(getLocalBounds());
        report(getWidth(), getHeight(), frame.scale());
        // RESIZE_PROBE_SETTLE: after the stack that resized it, tell the
        // wrapper the size again, so a host whose size the constrainer
        // snapped (VST3's onSize) is asked for the snapped one.
        if (settle && getParentComponent() != nullptr)
        {
            juce::Component::SafePointer<ProbeEditor> self(this);
            juce::MessageManager::callAsync(
                [self]
                {
                    if (self != nullptr && self->getParentComponent() != nullptr &&
                        self->getParentComponent()->getLocalBounds() != self->getBoundsInParent())
                    {
                        self->getParentComponent()->childBoundsChanged(self.getComponent());
                    }
                });
        }
    }

private:
    static gr::ScaleLimits wide()
    {
        return {.minimum = 0.25f, .maximum = 4.0f, .steps = {}};
    }

    void say(const char* what)
    {
        const auto* top = getTopLevelComponent();
        juce::Rectangle<int> content;
        if (const auto* window = dynamic_cast<const juce::ResizableWindow*>(top); window != nullptr)
        {
            if (const auto* c = window->getContentComponent(); c != nullptr)
            {
                content = c->getBounds();
            }
        }
        std::printf("| Standalone | %s | %s | %d x %d | %d x %d (%.3f) | %s |\n", mode.name.toRawUTF8(), what,
                    content.getWidth(), content.getHeight(), getWidth(), getHeight(),
                    static_cast<double>(frame.scale()),
                    content.getWidth() == getWidth() && content.getHeight() == getHeight() ? "yes" : "no");
        std::fflush(stdout);
    }

    void tick()
    {
        if (const auto s = takeRequest())
        {
            const auto size = gr::sizeAt(design, *s);
            setSize(size.x, size.y);
        }
        if (!scripted)
        {
            return;
        }
        ++ticks;
        auto* window = dynamic_cast<juce::ResizableWindow*>(getTopLevelComponent());
        switch (ticks)
        {
        case 15:
            say("opened");
            break;
        case 16:
        {
            const auto size = gr::sizeAt(design, 1.5f);
            setSize(size.x, size.y);
            break;
        }
        case 30:
            say("the plugin asks for 150 %");
            break;
        case 31:
            // A drag of the window's edge, as its peer constrains it.
            if (window != nullptr)
            {
                window->setBoundsConstrained(
                    window->getBounds().withSize(window->getWidth() + 57, window->getHeight() + 23));
            }
            break;
        case 45:
            say("the window dragged 57 x 23 larger");
            break;
        case 46:
            // A drag of the editor's own corner (ResizableCornerComponent).
            sizes.setBoundsForComponent(this, getBounds().withSize(getWidth() - 41, getHeight() + 90), false, false,
                                        true, true);
            break;
        case 60:
            say("its corner dragged 41 narrower, 90 taller");
            break;
        case 61:
            juce::JUCEApplicationBase::quit();
            break;
        default:
            break;
        }
    }

    Mode mode;
    toy::ToyRows rows;
    anoesis::gui::Theme theme;
    gr::ResizableFrame frame;
    gr::ScaleConstrainer sizes;
    bool scripted;
    bool settle;
    int ticks = 0;
    juce::TimedCallback timer;
};

juce::AudioProcessorEditor* ProbeProcessor::createEditor()
{
    return new ProbeEditor(*this, modeFromEnvironment()); // NOLINT(cppcoreguidelines-owning-memory)
}

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(); // NOLINT(readability-redundant-declaration)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ProbeProcessor(); // NOLINT(cppcoreguidelines-owning-memory)
}
