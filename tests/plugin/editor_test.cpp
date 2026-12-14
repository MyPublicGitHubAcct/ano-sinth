// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The editor, the bindings and the thread boundary as decided (M1.11 task 1,
// stage 2; docs/gui/editor.md#as-built): the editor on the processor, its
// tick, the linked drag, the readouts, editors opened and closed while
// playing, and the keyboard's and the wheels' way into the block. Its look,
// its controls, what a screen reader reads and the keyboard's hidden state
// as decided in task 2 (docs/gui/design.md#as-built).

#include "brutalis_theme.hpp"
#include "editor_layout.hpp"
#include "instance_settings.hpp"
#include "plugin_editor.hpp"
#include "plugin_processor.hpp"
#include "session_layout.hpp"

#include "allocation_counter.hpp"
#include "parameter_table.hpp"
#include "render_script.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis_gui/anoesis_gui.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{

namespace sc = anoesis::test::script;
namespace headless = anoesis::gui::headless;
using Catch::Matchers::WithinAbs;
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
    FAIL("no row " << id);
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

bool sameBits(const std::vector<float>& a, const std::vector<float>& b)
{
    return std::ranges::equal(a, b, [](float x, float y)
                              { return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y); });
}

/// The script through a processor at blocks of 64; with an editor, its tick
/// after every block (more often than a 30 Hz timer, to find any effect).
std::vector<float> renderWith(brutalis::PluginProcessor& p, const sc::Script& s, brutalis::PluginEditor* editor)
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

/// `blocks` blocks, `first` the first one's MIDI; the output, interleaved.
std::vector<float> play(brutalis::PluginProcessor& p, int blocks, const juce::MidiBuffer& first = {})
{
    std::vector<float> out;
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
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
    }
    return out;
}

/// One block per entry, each its entry's MIDI; before each, `before(b)`
/// (what the editor does between blocks). The output, interleaved.
std::vector<float> playBlocks(brutalis::PluginProcessor& p, const std::vector<juce::MidiBuffer>& perBlock,
                              const std::function<void(std::size_t)>& before = {})
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    for (std::size_t b = 0; b < perBlock.size(); ++b)
    {
        if (before)
        {
            before(b);
        }
        midi.clear();
        midi.addEvents(perBlock[b], 0, block, 0);
        p.processBlock(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
    }
    return out;
}

juce::MidiBuffer noteOn(int note, int velocity, int at = 0)
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::noteOn(1, note, static_cast<std::uint8_t>(velocity)), at);
    return m;
}

juce::MidiBuffer noteOff(int note, int at = 0)
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::noteOff(1, note), at);
    return m;
}

/// The messages of `a`, then those of `b`, each at its own sample.
juce::MidiBuffer joined(const juce::MidiBuffer& a, const juce::MidiBuffer& b)
{
    juce::MidiBuffer m;
    m.addEvents(a, 0, -1, 0);
    m.addEvents(b, 0, -1, 0);
    return m;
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

} // namespace

TEST_CASE("Editor: the processor makes Brutalis's editor, a control for every row", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    CHECK(inst.plugin().hasEditor());
    const std::unique_ptr<juce::AudioProcessorEditor> made(inst.plugin().createEditorAndMakeActive());
    auto* editor = dynamic_cast<brutalis::PluginEditor*>(made.get());
    REQUIRE(editor != nullptr);
    CHECK(inst.plugin().getActiveEditor() == editor);
    CHECK(editor->getWidth() > 0);
    CHECK(editor->getHeight() > 0);

    // Every row reachable: its control, bound to it, at its place in the
    // layout (task 4), shown if the view shows it, of the row's kind.
    using Role = anoesis::gui::Control::Role;
    const auto& rows = brutalis::parameterTable().rows;
    const auto& layout = brutalis::layout::editorLayout();
    REQUIRE(editor->controlCount() == rows.size());
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        CAPTURE(rows[r].id);
        auto& c = editor->control(r);
        CHECK(c.index() == r);
        const auto* place = brutalis::layout::find(layout, rows[r].id);
        REQUIRE(place != nullptr);
        CHECK(c.getBounds() == place->bounds);
        CHECK(c.isVisible() == brutalis::layout::shows(place->need, editor->view()));
        CHECK(editor->getLocalBounds().contains(editor->getLocalArea(&c, c.getLocalBounds())));
        switch (rows[r].kind)
        {
        case brutalis::Kind::continuous:
            CHECK(c.role() == Role::knob);
            break;
        case brutalis::Kind::toggle:
            CHECK(c.role() == Role::toggle);
            break;
        case brutalis::Kind::stepped:
            CHECK(c.role() == Role::stepper);
            break;
        case brutalis::Kind::choice:
            CHECK(c.role() == Role::menu);
            break;
        }
    }
    // As a wrapper closes it.
    inst.plugin().editorBeingDeleted(editor);
}

TEST_CASE("Editor: the adapter gives each row's value, default, steps and text as the table has them",
          "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const brutalis::EditorControls controls(inst.plugin());
    const auto& rows = brutalis::parameterTable().rows;
    REQUIRE(controls.size() == rows.size());
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        CAPTURE(rows[r].id);
        const auto& p = inst.plugin().parameter(r);
        CHECK_THAT(controls.value(r), WithinULP(p.getValue(), 0));
        CHECK_THAT(controls.defaultValue(r), WithinULP(p.getDefaultValue(), 0));
        int expected = rows[r].steps;
        if (rows[r].kind == brutalis::Kind::toggle)
        {
            expected = 2;
        }
        else if (rows[r].kind == brutalis::Kind::continuous)
        {
            expected = 0;
        }
        CHECK(controls.steps(r) == expected);
        for (const float v : {0.0f, 0.37f, 1.0f})
        {
            CHECK(controls.text(r, v) == p.getText(v, 64));
        }
    }
}

TEST_CASE("Editor: the output with the editor open is the output without one, to the bit", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto script = sc::busyScript(brutalis::parameterTable().rows.size());
    const Instance without;
    const Instance with;
    const auto editor = std::make_unique<brutalis::PluginEditor>(with.plugin());
    const auto a = renderWith(without.plugin(), script, nullptr);
    const auto b = renderWith(with.plugin(), script, editor.get());
    REQUIRE(a.size() == b.size());
    CHECK(sameBits(a, b));
}

TEST_CASE("Editor: a host's change shows at the next tick, one control repainting itself", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    CHECK(editor.tick().changed == 0);

    const std::size_t cutoff = row("filter.a.cutoff");
    inst.plugin().parameter(cutoff).setValueNotifyingHost(0.3f);
    CHECK_THAT(editor.control(cutoff).shown(), !WithinULP(0.3f, 0));
    const auto r = editor.tick();
    CHECK(r.changed == 1);
    CHECK(r.repainted == 1);
    CHECK_THAT(editor.control(cutoff).shown(), WithinULP(inst.plugin().parameter(cutoff).getValue(), 0));
    CHECK(editor.tick().changed == 0);

    // Every row moved: one repaint of their union.
    for (std::size_t i = 0; i < editor.controlCount(); ++i)
    {
        auto& p = inst.plugin().parameter(i);
        p.setValueNotifyingHost(p.getValue() > 0.5f ? 0.0f : 1.0f);
    }
    const auto all = editor.tick();
    CHECK(all.changed == editor.controlCount());
    CHECK(all.repainted == 0);
    CHECK_FALSE(all.area.isEmpty());

    // Drawn headless, the control shows its new value.
    inst.plugin().parameter(cutoff).setValueNotifyingHost(0.0f);
    (void)editor.tick();
    const auto low = headless::render(editor.control(cutoff));
    inst.plugin().parameter(cutoff).setValueNotifyingHost(1.0f);
    (void)editor.tick();
    CHECK(headless::differingPixels(low, headless::render(editor.control(cutoff))) > 50);
}

TEST_CASE("Editor: a drag on a linked amp envelope knob opens its partner's gesture", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    GestureLog log;
    inst.plugin().addListener(&log);
    inst.plugin().setAmpLink(true);
    const std::size_t a = row("amp_env.a.attack");
    const std::size_t b = row("amp_env.b.attack");

    headless::dragBy(editor.control(a), {24.0f, 24.0f}, -40.0f, 8);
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
    (void)play(inst.plugin(), 1);
    CHECK_THAT(inst.plugin().parameter(b).value(), WithinULP(inst.plugin().parameter(a).value(), 0));
    (void)editor.tick();
    CHECK_THAT(editor.control(b).shown(), WithinULP(inst.plugin().parameter(a).getValue(), 0));
    inst.plugin().removeListener(&log);
}

TEST_CASE("Editor: the readouts show the last block's, read whole", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    juce::MidiBuffer note;
    note.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    (void)play(inst.plugin(), 40, note);
    CHECK(editor.tick().changed >= 1);
    const auto r = inst.plugin().readout();
    CHECK(std::bit_cast<std::uint32_t>(editor.readouts().shown().left) == std::bit_cast<std::uint32_t>(r.left));
    CHECK(std::bit_cast<std::uint32_t>(editor.readouts().shown().right) == std::bit_cast<std::uint32_t>(r.right));
    CHECK(editor.readouts().shown().left > 0.0f);
    CHECK(editor.readouts().shown().activeVoices == r.activeVoices);
    CHECK(editor.readouts().shown().activeVoices > 0);
    CHECK(editor.readouts().shown().maximumVoices == r.maximumVoices);

    // A block that changes nothing it shows: no repaint.
    CHECK(editor.tick().changed == 0);
}

TEST_CASE("Editor: a key on the editor's keyboard plays as the host's note at the block's start, before its MIDI",
          "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    // The host's first block: the key's note-off at sample 0, which comes
    // after the editor's note-on, so that key is silenced at once; another
    // note at 10. Then a key held from block 20 to block 30, where the host
    // also sets oscillator A1's phase to 180° at sample 0, a point and a note
    // at one sample (the point first, as for the host's own MIDI; the engine
    // sounds the same in either order). A press at 0.8 is velocity 102 (0.8
    // of 127, rounded).
    const auto host0 = joined(noteOff(60), noteOn(64, 90, 10));
    const auto phase = static_cast<int>(row("osc.a1.phase"));
    const auto point = [&](brutalis::PluginProcessor& p, std::size_t b)
    {
        if (b == 20)
        {
            p.hostPoint(phase, 0, 0.5f, 0);
        }
    };
    std::vector<juce::MidiBuffer> reference(40);
    reference[0] = joined(noteOn(60, 102), host0);
    reference[20] = noteOn(67, 102);
    reference[30] = noteOff(67);
    const Instance ref;
    const auto expected = playBlocks(ref.plugin(), reference, [&](std::size_t b) { point(ref.plugin(), b); });

    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    std::vector<juce::MidiBuffer> hostOnly(40);
    hostOnly[0] = host0;
    const auto got = playBlocks(inst.plugin(), hostOnly,
                                [&](std::size_t b)
                                {
                                    point(inst.plugin(), b);
                                    if (b == 0)
                                    {
                                        editor.keys().noteOn(1, 60, 0.8f);
                                    }
                                    if (b == 20)
                                    {
                                        editor.keys().noteOn(1, 67, 0.8f);
                                    }
                                    if (b == 30)
                                    {
                                        editor.keys().noteOff(1, 67, 0.0f);
                                    }
                                });
    CHECK(sameBits(expected, got));
    // And the keys are heard: without them, the output differs.
    const Instance none;
    CHECK_FALSE(
        sameBits(expected, playBlocks(none.plugin(), hostOnly, [&](std::size_t b) { point(none.plugin(), b); })));
}

TEST_CASE("Editor: the wheels, moved many times between blocks, are the host's bend and CC 1 at the block's start",
          "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto chord = joined(noteOn(60, 100), noteOn(67, 100));
    juce::MidiBuffer wheels;
    wheels.addEvent(juce::MidiMessage::pitchWheel(1, brutalis::bendOf(0.9f)), 0);
    wheels.addEvent(juce::MidiMessage::controllerEvent(1, 1, brutalis::modOf(0.9f)), 0);
    juce::MidiBuffer centre;
    centre.addEvent(juce::MidiMessage::pitchWheel(1, 8192), 0);

    // The wheels' last values with the chord, and the pitch wheel let go at
    // block 20, back at its centre.
    std::vector<juce::MidiBuffer> reference(40);
    reference[0] = joined(wheels, chord);
    reference[20] = centre;
    const Instance ref;
    const auto expected = playBlocks(ref.plugin(), reference);

    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    std::vector<juce::MidiBuffer> hostOnly(40);
    hostOnly[0] = chord;
    const auto got = playBlocks(inst.plugin(), hostOnly,
                                [&](std::size_t b)
                                {
                                    if (b == 0)
                                    {
                                        for (int v = 0; v <= 10; ++v)
                                        {
                                            editor.bendWheel().move(0.5f + (0.04f * static_cast<float>(v)));
                                            editor.modWheel().move(0.09f * static_cast<float>(v));
                                        }
                                    }
                                    if (b == 20)
                                    {
                                        // Let go: the pitch wheel springs back.
                                        headless::click(editor.bendWheel(), {14.0f, 30.0f});
                                    }
                                });
    CHECK(sameBits(expected, got));
    CHECK(brutalis::bendOf(editor.bendWheel().position()) == 8192);
    CHECK(brutalis::modOf(editor.modWheel().position()) == brutalis::modOf(0.9f));
}

TEST_CASE("Editor: a full queue refuses a key, which isn't shown down; a release waits for room", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto capacity = anoesis::interop::KeyQueue::defaultCapacity;

    // What the block hears: the key and 255 presses of note 30 at block 0;
    // the key's release, which waited, at block 1.
    std::vector<juce::MidiBuffer> reference(20);
    reference[0] = noteOn(60, 102);
    for (int i = 1; i < capacity; ++i)
    {
        reference[0].addEvent(juce::MidiMessage::noteOn(1, 30, static_cast<std::uint8_t>(64)), 0);
    }
    reference[1] = noteOff(60);
    const Instance ref;
    const auto expected = playBlocks(ref.plugin(), reference);

    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    auto& queue = inst.plugin().keyQueue();
    editor.keys().noteOn(1, 60, 0.8f);
    int filled = 1;
    while (queue.press(30, 0.5f))
    {
        ++filled;
    }
    CHECK(filled == capacity);
    editor.keys().noteOn(1, 72, 0.8f);
    CHECK_FALSE(editor.keys().isNoteOn(1, 72)); // refused: not shown down
    editor.keys().noteOff(1, 60, 0.0f);
    CHECK(queue.heldBack() == 1); // kept

    const auto got = playBlocks(inst.plugin(), std::vector<juce::MidiBuffer>(20),
                                [&](std::size_t b)
                                {
                                    if (b == 1)
                                    {
                                        inst.plugin().messageTick(); // the processor's tick sends it
                                    }
                                });
    CHECK(queue.heldBack() == 0);
    CHECK(sameBits(expected, got));
}

TEST_CASE("Editor: closing the editor releases its keys", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    std::vector<juce::MidiBuffer> reference(30);
    reference[0] = joined(noteOn(60, 102), noteOn(64, 102));
    reference[10] = joined(noteOff(60), noteOff(64));
    const Instance ref;
    const auto expected = playBlocks(ref.plugin(), reference);

    const Instance inst;
    auto editor = std::make_unique<brutalis::PluginEditor>(inst.plugin());
    const auto got = playBlocks(inst.plugin(), std::vector<juce::MidiBuffer>(30),
                                [&](std::size_t b)
                                {
                                    if (b == 0)
                                    {
                                        editor->keys().noteOn(1, 60, 0.8f);
                                        editor->keys().noteOn(1, 64, 0.8f);
                                    }
                                    if (b == 10)
                                    {
                                        editor = nullptr;
                                    }
                                });
    CHECK(sameBits(expected, got));
}

TEST_CASE("Editor: a block taking the keyboard and the wheels allocates nothing", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    auto& queue = inst.plugin().keyQueue();
    auto& wheels = inst.plugin().wheelState();
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    midi.ensureSize(4096);
    (void)play(inst.plugin(), 4);
    while (queue.press(40, 0.5f))
    {
    }
    wheels.setBend(100);
    wheels.setMod(100);
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        inst.plugin().processBlock(buffer, midi);
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("Editor: editors open, edit, play and close while the audio thread plays", "[plugin][editor]")
{
    // Under tsan this is the check that the editor shares nothing
    // unsynchronised with the audio thread.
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
        auto editor = std::make_unique<brutalis::PluginEditor>(inst.plugin());
        auto second = std::make_unique<brutalis::PluginEditor>(inst.plugin()); // two on one processor
        for (int t = 0; t < 5; ++t)
        {
            (void)editor->tick();
            (void)second->tick();
            headless::dragBy(editor->control(cutoff), {24.0f, 24.0f}, -10.0f, 3);
            editor->keys().noteOn(1, 60 + t, 0.7f);
            editor->bendWheel().move(0.5f + (0.1f * static_cast<float>(t)));
            editor->modWheel().move(0.2f * static_cast<float>(t));
            if (t == 4)
            {
                editor->keyboardButton().onClick();
            }
            editor->keys().noteOff(1, 60 + t, 0.0f);
            inst.plugin().messageTick();
        }
        second = nullptr;
        editor = nullptr;
    }
    stop.store(true);
    audio.join();
    CHECK(blocks.load() > 0);
}

TEST_CASE("Editor: Brutalis's theme is Drafting, meets WCAG 2.2 AA, in the embedded IBM Plex", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const auto theme = brutalis::brutalisTheme();
    for (const auto& p : anoesis::gui::contrastFailures(theme))
    {
        FAIL_CHECK(p.what << ": " << anoesis::gui::contrast(p.fore, p.back) << " below " << p.minimum);
    }
    CHECK(theme.knob == anoesis::gui::KnobShape::line);
    CHECK(theme.toggle == anoesis::gui::SwitchShape::box);
    CHECK(theme.colour.panel == juce::Colour(0xfff5f3ed));
    CHECK(theme.colour.accent == juce::Colour(0xff1f5bc4));
    REQUIRE(theme.type.caption != nullptr);
    REQUIRE(theme.type.strong != nullptr);
    REQUIRE(theme.type.mono != nullptr);
    CHECK(theme.type.caption->getName() == "IBM Plex Sans Condensed");
    CHECK(theme.type.strong->getName() == "IBM Plex Sans Condensed");
    CHECK(theme.type.mono->getName() == "IBM Plex Mono");
    CHECK(theme.type.caption->getStyle() == "Medium");
    CHECK(theme.type.strong->getStyle() == "SemiBold");
    CHECK(theme.type.mono->getStyle() == "Regular");
    CHECK(theme.captionFont().getTypefacePtr() == theme.type.caption);
}

TEST_CASE("Editor: the adapter's names are the rows', its parsing the rows' own", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const brutalis::EditorControls controls(inst.plugin());
    const auto& rows = brutalis::parameterTable().rows;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        CAPTURE(rows[r].id);
        CHECK(controls.name(r).toStdString() == rows[r].name);
        // A value's own text reads back to a value that shows the same text.
        for (const float v : {0.0f, 0.37f, 1.0f})
        {
            const auto text = controls.text(r, v);
            const auto back = controls.parse(r, text);
            REQUIRE(back.has_value());
            CHECK(controls.text(r, back.value_or(-1.0f)) == text);
        }
        CHECK_FALSE(controls.parse(r, "not a value").has_value());
    }
}

TEST_CASE("Editor: a screen reader reads every control by its row's full name and the host's text", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    const brutalis::PluginEditor editor(inst.plugin());
    const auto& rows = brutalis::parameterTable().rows;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        CAPTURE(rows[r].id);
        const auto h = editor.control(r).createAccessibilityHandler();
        REQUIRE(h != nullptr);
        CHECK(h->getTitle().toStdString() == rows[r].name);
        REQUIRE(h->getValueInterface() != nullptr);
        const auto& p = inst.plugin().parameter(r);
        CHECK(h->getValueInterface()->getCurrentValueAsString() == p.getText(p.getValue(), 64));
        CHECK(editor.control(r).getWantsKeyboardFocus());
    }

    // A value typed through the handler is the host's text parsed, in one
    // gesture.
    GestureLog log;
    inst.plugin().addListener(&log);
    const std::size_t cutoff = row("filter.a.cutoff");
    const auto h = editor.control(cutoff).createAccessibilityHandler();
    const auto target = inst.plugin().parameter(cutoff).getText(0.25f, 64);
    h->getValueInterface()->setValueAsString(target);
    CHECK(inst.plugin().parameter(cutoff).getText(inst.plugin().parameter(cutoff).getValue(), 64) == target);
    CHECK(std::ranges::count(log.events(), static_cast<int>(cutoff)) == 1);
    CHECK(std::ranges::count(log.events(), -static_cast<int>(cutoff) - 1) == 1);
    inst.plugin().removeListener(&log);
}

TEST_CASE("Editor: the keyboard and the wheels hide by a button, and the session keeps it", "[plugin][editor]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    CHECK(inst.plugin().keyboardShown());
    brutalis::PluginEditor editor(inst.plugin());
    CHECK(editor.keyboardVisible());
    CHECK(editor.bendWheel().isVisible());
    const int tall = editor.getHeight();

    editor.keyboardButton().onClick();
    CHECK_FALSE(inst.plugin().keyboardShown());
    CHECK_FALSE(editor.keyboardVisible());
    CHECK_FALSE(editor.bendWheel().isVisible());
    CHECK_FALSE(editor.modWheel().isVisible());
    CHECK(editor.getHeight() < tall);

    // Saved with the session; a new instance's editor opens with it hidden.
    juce::MemoryBlock session;
    inst.plugin().getStateInformation(session);
    const Instance other;
    other.plugin().setStateInformation(session.getData(), static_cast<int>(session.getSize()));
    CHECK_FALSE(other.plugin().keyboardShown());
    {
        const brutalis::PluginEditor reopened(other.plugin());
        CHECK_FALSE(reopened.keyboardVisible());
        CHECK(reopened.getHeight() == editor.getHeight());
    }

    // A session that shows it, loaded behind the open editor: the next tick
    // follows.
    juce::MemoryBlock shown;
    other.plugin().showKeyboard(true);
    other.plugin().getStateInformation(shown);
    inst.plugin().setStateInformation(shown.getData(), static_cast<int>(shown.getSize()));
    CHECK(inst.plugin().keyboardShown());
    CHECK_FALSE(editor.keyboardVisible());
    (void)editor.tick();
    CHECK(editor.keyboardVisible());
    CHECK(editor.getHeight() == tall);
}

TEST_CASE("Editor: the wheels' positions as a bend and CC 1, the bend's centre exact", "[plugin][editor]")
{
    CHECK(brutalis::bendOf(0.0f) == 0);
    CHECK(brutalis::bendOf(0.5f) == 8192);
    CHECK(brutalis::bendOf(1.0f) == 16383);
    CHECK(brutalis::bendOf(0.25f) == 4096);
    CHECK(brutalis::bendOf(-1.0f) == 0);
    CHECK(brutalis::bendOf(2.0f) == 16383);
    CHECK(brutalis::modOf(0.0f) == 0);
    CHECK(brutalis::modOf(1.0f) == 127);
    CHECK(brutalis::modOf(0.5f) == 64);
    CHECK(brutalis::modOf(1.5f) == 127);
}

// ---------------------------------------------------------------------------
// Resizing as decided (M1.11 task 3; docs/gui/resizing.md#as-built)

namespace
{

/// Runs the size menu's item named `text`.
void runSizeItem(brutalis::PluginEditor& editor, const juce::String& text)
{
    const auto menu = editor.sizeMenu();
    for (juce::PopupMenu::MenuItemIterator it(menu); it.next();)
    {
        auto& item = it.getItem();
        if (item.text == text)
        {
            REQUIRE(item.action != nullptr);
            item.action();
            return;
        }
    }
    FAIL("no size item " << text);
}

/// The design's size at 100 %, as the editor holds it.
juce::Point<int> designOf(const brutalis::PluginEditor& editor)
{
    return {editor.design().getWidth(), editor.design().getHeight()};
}

/// The pixels in which two images of one size differ, outside the corner
/// (drawn on the editor at the screen's pixels, not the design's).
std::size_t differingOutsideCorner(juce::Image a, juce::Image b, int corner)
{
    for (auto* image : {&a, &b})
    {
        image->duplicateIfShared();
        juce::Graphics g(*image);
        g.setColour(juce::Colours::black);
        g.fillRect(image->getBounds().removeFromBottom(corner).removeFromRight(corner));
    }
    return headless::differingPixels(a, b);
}

} // namespace

TEST_CASE("Editor: resizable from its constructor, by its corner and a host, at the design's aspect, 75-200 %",
          "[plugin][editor][resize]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    CHECK(editor.isResizable());
    const auto corners =
        std::ranges::count_if(editor.getChildren(), [](const juce::Component* c)
                              { return dynamic_cast<const juce::ResizableCornerComponent*>(c) != nullptr; });
    CHECK(corners == 1);

    // A new instance with no default opens at 100 %: the editor is the design.
    const auto d = designOf(editor);
    CHECK_THAT(editor.scale(), WithinULP(1.0f, 0));
    CHECK(editor.getWidth() == d.x);
    CHECK(editor.getHeight() == d.y);

    auto* c = editor.getConstrainer();
    REQUIRE(c != nullptr);
    CHECK_THAT(c->getFixedAspectRatio(), WithinAbs(static_cast<double>(d.x) / d.y, 1e-12));
    CHECK(c->getMinimumWidth() == anoesis::gui::sizeAt(d, 0.75f).x);
    CHECK(c->getMaximumWidth() == anoesis::gui::sizeAt(d, 2.0f).x);

    // A drag on the corner, or a host's window: the editor takes the size the
    // constrainer gives; the zoom is the largest that fits, and the session
    // keeps it.
    c->setBoundsForComponent(&editor, editor.getBounds().withWidth(d.x * 3 / 2), false, false, false, true);
    CHECK(editor.getWidth() == d.x * 3 / 2);
    CHECK_THAT(editor.scale(), WithinAbs(1.5, 1.0 / d.y));
    CHECK_THAT(inst.plugin().editorScale(), WithinULP(editor.scale(), 0));
    // The design keeps its own size; nothing below the editor knows the zoom.
    CHECK(designOf(editor) == d);
    CHECK(editor.design().getTransform().mat00 > 1.4f);
}

TEST_CASE("Editor: the size menu's steps, and the session keeps the scale", "[plugin][editor][resize]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    const auto d = designOf(editor);
    const auto knob = editor.control(0).getBounds();

    runSizeItem(editor, "150 %");
    CHECK_THAT(editor.scale(), WithinULP(1.5f, 0));
    CHECK_THAT(inst.plugin().editorScale(), WithinULP(1.5f, 0));
    CHECK(editor.getWidth() == anoesis::gui::sizeAt(d, 1.5f).x);
    CHECK(editor.getHeight() == anoesis::gui::sizeAt(d, 1.5f).y);
    CHECK(editor.control(0).getBounds() == knob);

    // Saved with the session; a new instance's editor opens with it.
    juce::MemoryBlock session;
    inst.plugin().getStateInformation(session);
    const Instance other;
    other.plugin().setStateInformation(session.getData(), static_cast<int>(session.getSize()));
    CHECK_THAT(other.plugin().editorScale(), WithinULP(1.5f, 0));
    {
        const brutalis::PluginEditor reopened(other.plugin());
        CHECK_THAT(reopened.scale(), WithinULP(1.5f, 0));
        CHECK(reopened.getWidth() == editor.getWidth());
    }

    // A session at 75 %, loaded behind the open editor: the next tick follows.
    other.plugin().setEditorScale(0.75f);
    juce::MemoryBlock small;
    other.plugin().getStateInformation(small);
    inst.plugin().setStateInformation(small.getData(), static_cast<int>(small.getSize()));
    CHECK_THAT(editor.scale(), WithinULP(1.5f, 0));
    (void)editor.tick();
    CHECK_THAT(editor.scale(), WithinULP(0.75f, 0));
    CHECK(editor.getWidth() == anoesis::gui::sizeAt(d, 0.75f).x);

    // A scale whose size rounds to the editor's own is still met exactly, so
    // the editor and the session agree and the next tick has nothing to do.
    const float near = 0.7501f;
    REQUIRE(anoesis::gui::sizeAt(d, near) == anoesis::gui::sizeAt(d, 0.75f));
    inst.plugin().setEditorScale(near);
    (void)editor.tick();
    CHECK_THAT(editor.scale(), WithinULP(near, 0));
    CHECK_THAT(editor.design().getTransform().mat00, WithinULP(near, 0));
    CHECK_THAT(inst.plugin().editorScale(), WithinULP(near, 0));

    // A scale out of the range is its nearer end.
    inst.plugin().setEditorScale(5.0f);
    CHECK_THAT(inst.plugin().editorScale(), WithinULP(2.0f, 0));
    inst.plugin().setEditorScale(0.1f);
    CHECK_THAT(inst.plugin().editorScale(), WithinULP(0.75f, 0));
}

TEST_CASE("Editor: \"Set as default\" is the scale a new instance opens at", "[plugin][editor][resize]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    {
        brutalis::PluginEditor editor(inst.plugin());
        runSizeItem(editor, "125 %");
        runSizeItem(editor, "Set as default");
    }
    CHECK_THAT(inst.store->defaultScale(), WithinULP(1.25f, 0));

    // Another instance on the same store: a new one opens at the default, and
    // so does a session from before task 3, which holds no scale.
    const brutalis::InstanceSettings factory;
    const brutalis::PluginProcessor::Options options{.seed = 4, .store = inst.store.get(), .settings = factory};
    brutalis::PluginProcessor fresh(options);
    CHECK_THAT(fresh.editorScale(), WithinULP(1.25f, 0));
    fresh.setEditorScale(2.0f);
    // The corpus's session of version 2, saved before the scale was kept.
    juce::MemoryBlock old;
    REQUIRE(
        juce::File(juce::String(
                       (anoesis::test::defaultGoldenDirectory() / "sessions" / "version-2" / "init.session").string()))
            .loadFileAsData(old));
    fresh.setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    CHECK(fresh.lastLoad().unknown == 0);
    CHECK_THAT(fresh.editorScale(), WithinULP(1.25f, 0));

    // No default in the file, or one that isn't a number: 100 %. One out of
    // the range: its nearer end.
    const Instance clean;
    CHECK_THAT(clean.plugin().editorScale(), WithinULP(1.0f, 0));
    CHECK_THAT(clean.store->defaultScale(), WithinULP(1.0f, 0));
    const std::array broken{
        std::pair{std::numeric_limits<float>::quiet_NaN(), 1.0f},
        std::pair{std::numeric_limits<float>::infinity(), 1.0f},
        std::pair{9.0f, 2.0f},
    };
    for (const auto& [saved, opens] : broken)
    {
        CAPTURE(saved);
        REQUIRE(clean.store->saveDefaultScale(saved));
        clean.store->reload();
        const brutalis::PluginProcessor::Options o{.seed = 5, .store = clean.store.get(), .settings = factory};
        const brutalis::PluginProcessor p(o);
        CHECK_THAT(p.editorScale(), WithinULP(opens, 0));
    }
}

TEST_CASE("Editor: hiding the keyboard keeps the scale and the design's new aspect", "[plugin][editor][resize]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    runSizeItem(editor, "150 %");
    editor.keyboardButton().onClick();
    const auto d = designOf(editor);
    CHECK_THAT(editor.scale(), WithinULP(1.5f, 0));
    CHECK(editor.getWidth() == anoesis::gui::sizeAt(d, 1.5f).x);
    CHECK(editor.getHeight() == anoesis::gui::sizeAt(d, 1.5f).y);
    CHECK_THAT(editor.getConstrainer()->getFixedAspectRatio(), WithinAbs(static_cast<double>(d.x) / d.y, 1e-12));
}

TEST_CASE("Editor: at 200 % the editor draws what a display of twice the density draws", "[plugin][editor][resize]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    const Instance inst;
    brutalis::PluginEditor editor(inst.plugin());
    const auto atDensity = headless::render(editor, 2.0f);
    runSizeItem(editor, "200 %");
    const auto zoomed = headless::render(editor);
    REQUIRE(zoomed.getBounds() == atDensity.getBounds());
    CHECK(differingOutsideCorner(zoomed, atDensity, 48) == 0);
}

TEST_CASE("Editor: a knob's drag at 200 % is in the design's pixels", "[plugin][editor][resize]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    for (const float s : {1.0f, 2.0f})
    {
        CAPTURE(s);
        const Instance inst;
        brutalis::PluginEditor editor(inst.plugin());
        inst.plugin().setEditorScale(s);
        (void)editor.tick();
        const std::size_t r = row("filter_control.cutoff");
        auto& knob = editor.control(r);
        REQUIRE(knob.role() == anoesis::gui::Control::Role::knob);
        const float before = inst.plugin().parameter(r).getValue();
        // 50 px of the editor, towards the middle of the range.
        const float dy = before > 0.5f ? 50.0f : -50.0f;
        const auto centre = editor.getLocalPoint(&knob, knob.getLocalBounds().getCentre().toFloat());
        const auto from = knob.getLocalPoint(&editor, centre);
        const auto to = knob.getLocalPoint(&editor, centre.translated(0.0f, dy));
        headless::dragBy(knob, from, to.y - from.y);
        const float moved = std::abs(inst.plugin().parameter(r).getValue() - before);
        CHECK_THAT(moved, WithinAbs(0.2 / s, 1e-4));
    }
}

TEST_CASE("Editor: the scale's names are in the tracked lists", "[plugin][editor][resize]")
{
    CHECK(brutalis::session::scaleName == "ui.scale");
    CHECK(brutalis::SettingsStore::defaultScaleKey == "default_scale");
    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "editor_names.txt"};
    REQUIRE(file.good());
    std::set<std::pair<std::string, std::string>> list;
    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        std::pair<std::string, std::string> e;
        fields >> e.first >> e.second;
        list.insert(e);
    }
    // A new name: append "<kind> <name>" to tests/golden/parameters/editor_names.txt;
    // one removed or renamed: names are permanent once released.
    const std::set<std::pair<std::string, std::string>> names{
        {"setting", std::string{brutalis::SettingsStore::defaultScaleKey}},
        {"setting", std::string{brutalis::SettingsStore::cutoffInHzKey}},
    };
    CHECK(list == names);
}
