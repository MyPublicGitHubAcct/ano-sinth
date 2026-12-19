// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// M1.11 task 1, stage 1 (docs/gui/editor.md): the prototype editor on the
// real processor, and the keyboard's and the wheels' ways into the block.

#include "editor_candidates.hpp"

#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "render_script.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

namespace ed = anoesis::test::editor;
namespace sc = anoesis::test::script;
using Catch::Matchers::WithinULP;

constexpr int block = 64;

std::size_t row(std::string_view id)
{
    const auto& rows = brutalis::parameterTable().rows;
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        if (rows[i].id == id)
        {
            return i;
        }
    }
    FAIL_CHECK("no row " << id);
    return 0;
}

/// A processor of its own: a settings file in a temporary folder, seed 3.
struct Instance
{
    juce::File root = juce::File::createTempFile("brutalis-editor");
    std::unique_ptr<brutalis::SettingsStore> store;
    std::unique_ptr<brutalis::PluginProcessor> processor;

    Instance()
    {
        REQUIRE(root.createDirectory());
        store = std::make_unique<brutalis::SettingsStore>(root.getChildFile("Brutalis.settings"));
        const brutalis::InstanceSettings settings;
        const brutalis::PluginProcessor::Options options{
            .seed = 3,
            .store = store.get(),
            .settings = settings,
        };
        processor = std::make_unique<brutalis::PluginProcessor>(options);
        processor->setRateAndBufferSizeDetails(sc::rate, block);
        processor->prepareToPlay(sc::rate, block);
    }
    ~Instance()
    {
        processor = nullptr;
        store = nullptr;
        (void)root.deleteRecursively();
    }
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;

    [[nodiscard]] brutalis::PluginProcessor& plugin() const
    {
        return *processor;
    }
};

/// The script through a processor at blocks of 64; with an editor, its tick
/// after every block, as a 30 Hz timer would at a block of 64 often run
/// between blocks (more often than a real one, to find any effect).
std::vector<float> renderWith(brutalis::PluginProcessor& p, const sc::Script& s, ed::PrototypeEditor* editor)
{
    std::vector<float> out;
    out.reserve(static_cast<std::size_t>(sc::length) * 2);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    for (int start = 0; start < sc::length; start += block)
    {
        for (const auto& c : s.changes)
        {
            if (c.sample >= start && c.sample < start + block)
            {
                p.parameter(c.row).setValueNotifyingHost(c.normalised);
            }
        }
        midi.clear();
        midi.addEvents(s.midi, start, block, -start);
        p.processBlock(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
        if (editor != nullptr)
        {
            (void)editor->tick();
        }
    }
    return out;
}

bool sameBits(const std::vector<float>& a, const std::vector<float>& b)
{
    return std::ranges::equal(a, b, [](float x, float y)
                              { return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y); });
}

/// The gestures the host is told of, in order: +row a begin, -row-1 an end.
class GestureLog final : public juce::AudioProcessorListener
{
public:
    void audioProcessorParameterChanged(juce::AudioProcessor* /*p*/, int /*index*/, float /*value*/) override {}
    void audioProcessorChanged(juce::AudioProcessor* /*p*/, const ChangeDetails& /*d*/) override {}
    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor* /*p*/, int index) override
    {
        const std::scoped_lock l(lock);
        log.push_back(index);
    }
    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor* /*p*/, int index) override
    {
        const std::scoped_lock l(lock);
        log.push_back(-index - 1);
    }
    [[nodiscard]] std::vector<int> events() const
    {
        const std::scoped_lock l(lock);
        return log;
    }

private:
    mutable std::mutex lock;
    std::vector<int> log;
};

void play(brutalis::PluginProcessor& p, int blocks, const juce::MidiBuffer& first = {})
{
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    for (int b = 0; b < blocks; ++b)
    {
        midi.clear();
        if (b == 0)
        {
            midi.addEvents(first, 0, block, 0);
        }
        p.processBlock(buffer, midi);
    }
}

/// Note-ons and note-offs in a buffer.
std::pair<int, int> notes(const juce::MidiBuffer& midi)
{
    int on = 0;
    int off = 0;
    for (const auto m : midi)
    {
        const auto msg = m.getMessage();
        if (msg.isNoteOn())
        {
            ++on;
        }
        else if (msg.isNoteOff())
        {
            ++off;
        }
    }
    return {on, off};
}

} // namespace

TEST_CASE("Editor prototype: the output with an editor open is the output without one, to the bit",
          "[plugin][editor-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto script = sc::busyScript(brutalis::parameterTable().rows.size());
    const Instance without;
    const Instance with;
    const auto editor = std::make_unique<ed::PrototypeEditor>(with.plugin(), ed::Refresh::manual);
    const auto a = renderWith(without.plugin(), script, nullptr);
    const auto b = renderWith(with.plugin(), script, editor.get());
    REQUIRE(a.size() == b.size());
    CHECK(sameBits(a, b));
    CHECK(editor->ticks() == static_cast<std::size_t>(sc::length / block));
}

TEST_CASE("Editor prototype: a host's change shows at the next tick, in the table's text",
          "[plugin][editor-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    ed::PrototypeEditor editor(inst.plugin(), ed::Refresh::manual);
    CHECK(editor.tick() == 0);

    const std::size_t cutoff = row("filter.a.cutoff");
    inst.plugin().parameter(cutoff).setValueNotifyingHost(0.3f);
    CHECK(editor.tick() == 1);
    CHECK_THAT(editor.knob(cutoff).shown(), WithinULP(inst.plugin().parameter(cutoff).value(), 0));
    CHECK(editor.tick() == 0);

    // Gathered, the same values show; no knob repaints itself.
    ed::PrototypeEditor gathered(inst.plugin(), ed::Refresh::manual, ed::Repaint::gathered);
    CHECK(gathered.tick() == 0);
    inst.plugin().parameter(cutoff).setValueNotifyingHost(0.6f);
    CHECK(gathered.tick() == 1);
    CHECK_THAT(gathered.knob(cutoff).shown(), WithinULP(inst.plugin().parameter(cutoff).value(), 0));
    CHECK(gathered.knob(cutoff).repaints() == 0);

    const ed::ProcessorTable table(inst.plugin());
    for (std::size_t r = 0; r < table.size(); ++r)
    {
        const float v = inst.plugin().parameter(r).value();
        CHECK(table.text(r, v) == inst.plugin().parameter(r).getText(v, 64).toStdString());
    }
}

TEST_CASE("Editor prototype: a drag on a linked amp envelope knob opens its partner's gesture",
          "[plugin][editor-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    ed::PrototypeEditor editor(inst.plugin(), ed::Refresh::manual);
    GestureLog log;
    inst.plugin().addListener(&log);
    inst.plugin().setAmpLink(true);
    const std::size_t a = row("amp_env.a.attack");
    const std::size_t b = row("amp_env.b.attack");

    anoesis::test::gui_binding::dragBy(editor.knob(a), {24.0f, 24.0f}, -40.0f, 8, {});
    const auto events = log.events();
    const auto count = [&](int e)
    {
        return std::ranges::count(events, e);
    };
    CHECK(count(static_cast<int>(a)) == 1);
    CHECK(count(static_cast<int>(b)) == 1);
    CHECK(count(-static_cast<int>(a) - 1) == 1);
    CHECK(count(-static_cast<int>(b) - 1) == 1);

    // The partner moves with the knob; its knob shows it at the next tick.
    play(inst.plugin(), 1);
    CHECK_THAT(inst.plugin().parameter(b).value(), WithinULP(inst.plugin().parameter(a).value(), 0));
    (void)editor.tick();
    CHECK_THAT(editor.knob(b).shown(), WithinULP(inst.plugin().parameter(a).value(), 0));
    inst.plugin().removeListener(&log);
}

TEST_CASE("Editor prototype: the readouts show the last block's, read whole", "[plugin][editor-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    ed::PrototypeEditor editor(inst.plugin(), ed::Refresh::manual);
    juce::MidiBuffer note;
    note.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    play(inst.plugin(), 40, note);
    CHECK(editor.tick() >= 1);
    const auto r = inst.plugin().readout();
    CHECK(std::bit_cast<std::uint32_t>(editor.readouts().shown().left) == std::bit_cast<std::uint32_t>(r.left));
    CHECK(editor.readouts().shown().left > 0.0f);
    CHECK(editor.readouts().shown().activeVoices == r.activeVoices);
    CHECK(editor.readouts().shown().activeVoices > 0);
}

TEST_CASE("Editor prototype: editors open, edit and close while the audio thread plays", "[plugin][editor-candidates]")
{
    // Under tsan this is the check that the editor shares nothing unsynchronised
    // with the audio thread.
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    std::atomic<bool> stop{false};
    std::atomic<int> blocks{0};
    std::thread audio(
        [&]
        {
            juce::AudioBuffer<float> buffer(2, block);
            juce::MidiBuffer midi;
            int b = 0;
            while (!stop.load())
            {
                midi.clear();
                if (b % 50 == 0)
                {
                    midi.addEvent(juce::MidiMessage::noteOn(1, 48 + (b % 24), 0.8f), 0);
                }
                inst.plugin().processBlock(buffer, midi);
                blocks.fetch_add(1);
                ++b;
            }
        });
    const std::size_t cutoff = row("filter.a.cutoff");
    for (int round = 0; round < 20; ++round)
    {
        auto editor = std::make_unique<ed::PrototypeEditor>(inst.plugin(), ed::Refresh::manual);
        for (int t = 0; t < 5; ++t)
        {
            (void)editor->tick();
            anoesis::test::gui_binding::dragBy(editor->knob(cutoff), {24.0f, 24.0f}, -10.0f, 3, {});
            inst.plugin().messageTick();
        }
        editor = nullptr;
    }
    stop.store(true);
    audio.join();
    CHECK(blocks.load() > 0);
}

TEST_CASE("Keyboard prototype: a key reaches the next block", "[plugin][editor-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    std::vector<std::unique_ptr<ed::KeyboardInput>> keyboards;
    keyboards.push_back(ed::stateKeyboard());
    keyboards.push_back(ed::collectorKeyboard(sc::rate));
    keyboards.push_back(ed::fifoKeyboard(256));
    for (std::size_t k = 0; k < keyboards.size(); ++k)
    {
        CAPTURE(k);
        ed::KeyboardFront front(inst.plugin(), *keyboards[k], nullptr);
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer host;
        REQUIRE(keyboards[k]->press(60, 0.8f));
        // The collector spreads messages by their arrival time, so give it two.
        int on = 0;
        for (int b = 0; b < 2 && on == 0; ++b)
        {
            front.processBlock(buffer, host);
            on += notes(front.lastMidi()).first;
        }
        CHECK(on == 1);
        keyboards[k]->release(60);
        int off = 0;
        for (int b = 0; b < 2 && off == 0; ++b)
        {
            front.processBlock(buffer, host);
            off += notes(front.lastMidi()).second;
        }
        CHECK(off == 1);
    }
}

TEST_CASE("Keyboard prototype: a full queue refuses a press and keeps a release until there is room",
          "[plugin][editor-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    // AbstractFifo keeps one slot free: a capacity of 9 holds 8.
    const auto keyboard = ed::fifoKeyboard(9);
    std::vector<int> down;
    for (int n = 40; n < 60; ++n)
    {
        if (keyboard->press(n, 0.5f))
        {
            down.push_back(n);
        }
    }
    CHECK(down.size() == 8);
    for (const int n : down)
    {
        keyboard->release(n); // the queue is full: each is kept back
    }
    ed::KeyboardFront front(inst.plugin(), *keyboard, nullptr);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer host;
    int on = 0;
    int off = 0;
    for (int b = 0; b < 4; ++b)
    {
        front.processBlock(buffer, host);
        const auto [o, f] = notes(front.lastMidi());
        on += o;
        off += f;
        keyboard->retry(); // the message thread's tick
    }
    CHECK(on == 8);
    CHECK(off == 8);
}

TEST_CASE("Wheel prototype: as a state, a wheel moved many times between blocks is one message",
          "[plugin][editor-candidates]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const auto keyboard = ed::fifoKeyboard(256);
    ed::WheelState wheels;
    ed::KeyboardFront front(inst.plugin(), *keyboard, &wheels);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer host;
    for (int v = 0; v < 60; ++v)
    {
        wheels.setBend(8192 + (v * 100));
        wheels.setMod(v);
    }
    front.processBlock(buffer, host);
    int bends = 0;
    int mods = 0;
    for (const auto m : front.lastMidi())
    {
        const auto msg = m.getMessage();
        if (msg.isPitchWheel())
        {
            ++bends;
            CHECK(msg.getPitchWheelValue() == 8192 + (59 * 100));
        }
        if (msg.isController() && msg.getControllerNumber() == 1)
        {
            ++mods;
            CHECK(msg.getControllerValue() == 59);
        }
    }
    CHECK(bends == 1);
    CHECK(mods == 1);
    front.processBlock(buffer, host);
    CHECK(front.lastMidi().isEmpty()); // nothing new
}
