// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// MIDI control as decided (M1.9 task 5, stage 2;
// docs/interop/midi-control.md#as-built): the default map against its
// tracked list and the manual's; the plugin against the stage-1 prototype at
// the decided settings, to the bit; learn and forget, one map live in every
// instance of a process and saved for the next; the specials; the "respond
// to CCs" and pickup settings; the host told from the message thread only;
// no allocation; the threads.

#include "midi_candidates.hpp"

#include "allocation_counter.hpp"
#include "earlier_settings.hpp"
#include "instance_settings.hpp"
#include "midi_control.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace mc = anoesis::test::midi;
namespace io = anoesis::interop;

namespace
{

constexpr int block = 512;
constexpr double rate = 48000.0;
constexpr std::uint64_t seed = 7;

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool sameOutput(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::ranges::equal(a, b, [](float x, float y) { return sameBits(x, y); });
}

const std::vector<brutalis::Row>& rows()
{
    return brutalis::parameterTable().rows;
}

std::size_t row(std::string_view id)
{
    const auto r = brutalis::rowIndex(id);
    REQUIRE(r.has_value());
    return r.value_or(0);
}

/// A row no default CC drives.
std::size_t unmappedRow()
{
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        const bool mapped = std::ranges::any_of(brutalis::midi::defaultCcs(), [&](const brutalis::midi::DefaultCc& e)
                                                { return e.id == rows()[r].id; });
        if (!mapped && rows()[r].kind == io::ParameterKind::continuous)
        {
            return r;
        }
    }
    return 0;
}

/// A temporary folder for a settings file, removed with it.
struct MidiFolder
{
    juce::File folder = juce::File::createTempFile("brutalis-midi");
    MidiFolder()
    {
        REQUIRE(folder.createDirectory());
    }
    ~MidiFolder()
    {
        folder.deleteRecursively();
    }
    MidiFolder(const MidiFolder&) = delete;
    MidiFolder& operator=(const MidiFolder&) = delete;
    MidiFolder(MidiFolder&&) = delete;
    MidiFolder& operator=(MidiFolder&&) = delete;

    [[nodiscard]] juce::File file() const
    {
        return folder.getChildFile("Brutalis.settings");
    }
};

/// A processor on `store`, at the earlier prototypes' settings, prepared.
std::unique_ptr<brutalis::PluginProcessor> processorOn(brutalis::SettingsStore& store)
{
    auto p = std::make_unique<brutalis::PluginProcessor>(brutalis::PluginProcessor::Options{
        .seed = seed,
        .store = &store,
        .settings = anoesis::test::earlierSettings(),
    });
    p->setRateAndBufferSizeDetails(rate, block);
    p->prepareToPlay(rate, block);
    return p;
}

juce::MidiMessage cc(int number, int value, int channel = 1)
{
    return juce::MidiMessage::controllerEvent(channel, number, value);
}

juce::MidiBuffer heldNote()
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::noteOn(1, 48, std::uint8_t{100}), 0);
    return m;
}

/// Renders `script` in blocks, the message thread's tick every `tickEvery`
/// samples (0: never). L then R.
std::vector<float> render(brutalis::PluginProcessor& p, const juce::MidiBuffer& script, int length = 12000,
                          int tickEvery = 0)
{
    std::vector<float> out;
    out.reserve(static_cast<std::size_t>(length) * 2);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    int sinceTick = 0;
    for (int start = 0; start < length; start += block)
    {
        const int n = std::min(block, length - start);
        buffer.setSize(2, n, false, false, true);
        midi.clear();
        midi.addEvents(script, start, n, -start);
        p.processBlock(buffer, midi);
        for (int i = 0; i < n; ++i)
        {
            out.push_back(buffer.getSample(0, i));
            out.push_back(buffer.getSample(1, i));
        }
        sinceTick += n;
        if (tickEvery > 0 && sinceTick >= tickEvery)
        {
            sinceTick = 0;
            p.messageTick();
        }
    }
    return out;
}

/// One block with `midi`.
void blockWith(brutalis::PluginProcessor& p, const juce::MidiBuffer& midi)
{
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer m{midi};
    p.processBlock(buffer, m);
}

void blockWith(brutalis::PluginProcessor& p, const juce::MidiMessage& m, int at = 0)
{
    juce::MidiBuffer midi;
    midi.addEvent(m, at);
    blockWith(p, midi);
}

/// The host value a CC gives a row.
float ccValue(std::size_t r, int value)
{
    return io::hostValueForCc(brutalis::parameterSpecs()[r], value);
}

/// What a host's wrapper hears: the processor's listener, with the thread.
struct HostEar final : juce::AudioProcessorListener
{
    struct Heard
    {
        int index = 0;
        float value = 0.0f;
        bool inBlock = false;
    };
    std::atomic<bool>* inBlock = nullptr;
    std::mutex lock;
    std::vector<Heard> heard;

    void audioProcessorParameterChanged(juce::AudioProcessor* /*processor*/, int index, float value) override
    {
        const std::scoped_lock hold{lock};
        heard.push_back(Heard{.index = index, .value = value, .inBlock = inBlock->load()});
    }
    void audioProcessorChanged(juce::AudioProcessor* /*processor*/, const ChangeDetails& /*details*/) override {}
};

} // namespace

TEST_CASE("MIDI control: the default map is the manual's, 77 knobs, in its tracked list", "[plugin][midi]")
{
    const auto map = brutalis::midi::defaultCcs();
    CHECK(map.size() == 77);
    // The manual's, less the three CCs the engine reads.
    std::vector<std::pair<int, std::string>> manual;
    for (const auto& e : mc::manualMap())
    {
        if (!e.id.empty())
        {
            manual.emplace_back(e.cc, std::string{e.id});
        }
    }
    std::vector<std::pair<int, std::string>> ours;
    ours.reserve(map.size());
    for (const auto& e : map)
    {
        ours.emplace_back(e.cc, std::string{e.id});
        CHECK(brutalis::rowIndex(e.id).has_value());
        CHECK(std::ranges::find(brutalis::midi::engineCcs, e.cc) == brutalis::midi::engineCcs.end());
    }
    CHECK(ours == manual);

    // The tracked list: "<cc> <id>".
    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "default_ccs.txt"};
    REQUIRE(file.good());
    std::vector<std::pair<int, std::string>> listed;
    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        std::pair<int, std::string> e;
        fields >> e.first >> e.second;
        listed.push_back(e);
    }
    // A change to the default map: change tests/golden/parameters/default_ccs.txt with it, on purpose.
    CHECK(listed == ours);

    // A new user's map is the default map; the engine's CCs are never in it.
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    CHECK(store.respondsToCcs());
    CHECK_FALSE(store.picksUp());
    for (const auto& e : map)
    {
        CHECK(store.midiMap().target(e.cc) == static_cast<std::int32_t>(row(e.id)));
    }
    for (const int c : brutalis::midi::engineCcs)
    {
        CHECK(store.midiMap().isReserved(c));
    }
}

TEST_CASE("MIDI control: the laws are the prototype's at the decided settings, every row, every value",
          "[plugin][midi]")
{
    const auto specs = brutalis::parameterSpecs();
    const mc::Settings decided{};
    std::size_t differ = 0;
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        CHECK(io::isBipolar(specs[r]) == mc::isBipolar(rows()[r]));
        for (int v = 0; v < 128; ++v)
        {
            differ += sameBits(io::hostValueForCc(specs[r], v), mc::hostValueOf(rows()[r], v, decided)) ? 0U : 1U;
        }
    }
    CHECK(differ == 0);
    for (int v = 0; v < 128; ++v)
    {
        CHECK(io::bendForCc(v) == mc::bendOf(v, mc::Law::centredBipolar));
    }
}

TEST_CASE("MIDI control: the plugin is the stage-1 prototype at the decided settings, to the bit", "[plugin][midi]")
{
    // CCs on the default map's knobs, bipolar and not, at their samples
    // across blocks, a note held, and the timer's tick between blocks.
    auto script = heldNote();
    const std::array<int, 12> numbers{74, 71, 14, 12, 86, 7, 8, 105, 112, 96, 119, 76};
    for (int i = 0; i < 120; ++i)
    {
        script.addEvent(cc(numbers[static_cast<std::size_t>(i) % numbers.size()], (i * 53) % 128), 100 + (i * 97));
    }
    script.addEvent(cc(1, 90), 3000); // the wheel: the engine's
    constexpr int length = 14000;

    // The prototype: its front before a processor that doesn't respond to CCs.
    auto proto = mc::makeProcessor(seed, block);
    const auto map = std::make_shared<mc::CcMap>();
    map->reset(mc::Defaults::manual);
    mc::MidiFront front{*proto, map, mc::Settings{.view = mc::HostView::messageNotify}};
    const auto expected =
        mc::render(front, *proto, script, mc::Render{.length = length, .block = block, .timerEvery = block});

    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    auto p = processorOn(store);
    const auto got = render(*p, script, length, block);
    CHECK(sameOutput(expected, got));
    for (std::size_t r = 0; r < rows().size(); ++r)
    {
        CAPTURE(rows()[r].id);
        CHECK(sameBits(p->parameter(r).getValue(), proto->parameter(r).getValue()));
    }
    CHECK(p->ccMoves() == front.moved());
    CHECK_FALSE(sameOutput(got, render(*processorOn(store), heldNote(), length)));
}

TEST_CASE("MIDI control: learn takes the next CC but the engine's, one to one, live in every instance, saved",
          "[plugin][midi]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    auto a = processorOn(store);
    auto b = processorOn(store);
    const auto target = unmappedRow();
    const auto t = static_cast<std::int32_t>(target);
    store.midiMap().arm(t);
    // The wheel and the pedal: the engine's, not learned.
    blockWith(*a, cc(1, 20));
    blockWith(*a, cc(64, 127));
    CHECK(store.midiMap().armedTarget() == t);
    blockWith(*a, cc(30, 100, 3));
    CHECK(store.midiMap().target(30) == t);
    CHECK(sameBits(a->parameter(target).getValue(), ccValue(target, 100)));
    // The other instance in the process has it at once.
    blockWith(*b, cc(30, 10, 16)); // and on any channel
    CHECK(sameBits(b->parameter(target).getValue(), ccValue(target, 10)));

    // Saved by the message thread's tick, for the next process.
    CHECK(brutalis::SettingsStore{temp.file()}.midiMap().target(30) == io::CcMap::none);
    a->messageTick();
    CHECK(brutalis::SettingsStore{temp.file()}.midiMap().target(30) == t);

    // One to one: a default CC learned to the knob leaves its own knob.
    const auto ctrl = row("filter_control.cutoff");
    store.midiMap().arm(t);
    blockWith(*a, cc(74, 64));
    CHECK(store.midiMap().target(74) == t);
    CHECK(store.midiMap().target(30) == io::CcMap::none);
    CHECK(store.midiMap().ccOf(static_cast<std::int32_t>(ctrl)) == -1);
    const float before = a->parameter(ctrl).getValue();
    blockWith(*a, cc(74, 3));
    CHECK(sameBits(a->parameter(ctrl).getValue(), before));
    b->messageTick();

    // Forget lasts (MC9); reset to defaults brings the default map back.
    REQUIRE(store.forget(t));
    CHECK(store.midiMap().ccOf(t) == -1);
    CHECK(brutalis::SettingsStore{temp.file()}.midiMap().target(74) == io::CcMap::none);
    REQUIRE(store.resetMidiMap());
    CHECK(store.midiMap().target(74) == static_cast<std::int32_t>(ctrl));
    const brutalis::SettingsStore next{temp.file()};
    CHECK(brutalis::midi::mapText(next.midiMap()) == brutalis::midi::mapText(store.midiMap()));
}

TEST_CASE("MIDI control: a saved map loads tolerantly; one emptied stays empty; none is the default map",
          "[plugin][midi]")
{
    const MidiFolder temp;
    {
        io::UserSettingsFile f{temp.file(), "anoesis.brutalis.settings"};
        f.setText(brutalis::SettingsStore::midiMapKey, "74=filter.a.cutoff;1=filter.b.cutoff;30=no.such.row;31=bend;"
                                                       "32=program;33=bank;oops;");
        REQUIRE(f.save());
    }
    brutalis::SettingsStore store{temp.file()};
    CHECK(store.midiMap().target(74) == static_cast<std::int32_t>(row("filter.a.cutoff")));
    CHECK(store.midiMap().target(1) == io::CcMap::none);
    CHECK(store.midiMap().target(30) == io::CcMap::none);
    CHECK(store.midiMap().target(31) == brutalis::midi::targetNumber(brutalis::midi::Target::bend));
    CHECK(store.midiMap().target(32) == brutalis::midi::targetNumber(brutalis::midi::Target::program));
    CHECK(store.midiMap().target(33) == brutalis::midi::targetNumber(brutalis::midi::Target::bank));
    CHECK(store.midiMap().target(72) == io::CcMap::none); // not the defaults: the file's map
    CHECK(brutalis::midi::mapText(store.midiMap()) == "31=bend;32=program;33=bank;74=filter.a.cutoff;");

    store.midiMap().clear();
    REQUIRE(store.saveMidiMap());
    CHECK(brutalis::midi::mapText(brutalis::SettingsStore{temp.file()}.midiMap()).empty());
}

TEST_CASE("MIDI control: a CC learned to the bend is a centred bend at its sample; program and bank keep the value",
          "[plugin][midi]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    REQUIRE(store.midiMap().assign(40, brutalis::midi::targetNumber(brutalis::midi::Target::bend)));
    REQUIRE(store.midiMap().assign(41, brutalis::midi::targetNumber(brutalis::midi::Target::program)));
    REQUIRE(store.midiMap().assign(42, brutalis::midi::targetNumber(brutalis::midi::Target::bank)));

    // At 64: no bend at all.
    auto rest = heldNote();
    rest.addEvent(cc(40, 64), 1000);
    CHECK(sameOutput(render(*processorOn(store), rest), render(*processorOn(store), heldNote())));
    // At 127: the bend's top, at the CC's sample.
    auto top = heldNote();
    top.addEvent(cc(40, 127), 1000);
    auto wheel = heldNote();
    wheel.addEvent(juce::MidiMessage::pitchWheel(1, 16383), 1000);
    CHECK(sameOutput(render(*processorOn(store), top), render(*processorOn(store), wheel)));

    auto p = processorOn(store);
    CHECK(p->learnedProgram() == -1);
    CHECK(p->learnedBank() == -1);
    juce::MidiBuffer m;
    m.addEvent(cc(41, 9), 5);
    m.addEvent(cc(42, 2), 6);
    blockWith(*p, m);
    CHECK(p->learnedProgram() == 9);
    CHECK(p->learnedBank() == 2);
}

TEST_CASE("MIDI control: \"respond to CCs\" off: no knob moves, no learn, the engine's CCs still work",
          "[plugin][midi]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    REQUIRE(store.setRespondToCcs(false));
    CHECK_FALSE(brutalis::SettingsStore{temp.file()}.respondsToCcs());
    auto p = processorOn(store);
    const auto ctrl = row("filter_control.cutoff");
    const float before = p->parameter(ctrl).getValue();
    blockWith(*p, cc(74, 3));
    CHECK(sameBits(p->parameter(ctrl).getValue(), before));
    store.midiMap().arm(static_cast<std::int32_t>(unmappedRow()));
    blockWith(*p, cc(30, 3));
    CHECK(store.midiMap().target(30) == io::CcMap::none);
    store.midiMap().disarm();

    // A script of CCs plays as if none came but the wheel.
    auto withCcs = heldNote();
    auto wheelOnly = heldNote();
    for (int i = 0; i < 20; ++i)
    {
        withCcs.addEvent(cc(72 + (i % 4), i * 6), 200 + (i * 400));
    }
    withCcs.addEvent(cc(1, 100), 2000);
    wheelOnly.addEvent(cc(1, 100), 2000);
    CHECK(sameOutput(render(*processorOn(store), withCcs), render(*processorOn(store), wheelOnly)));
    REQUIRE(store.setRespondToCcs(true));
    blockWith(*p, cc(74, 3));
    CHECK(sameBits(p->parameter(ctrl).getValue(), ccValue(ctrl, 3)));
}

TEST_CASE("MIDI control: jump by default; with pickup on, a knob moved elsewhere waits for the controller",
          "[plugin][midi]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    const auto pan = row("osc.a1.pan");
    const auto sweep = []
    {
        juce::MidiBuffer m;
        for (int v = 0; v < 128; ++v)
        {
            m.addEvent(cc(14, v), v);
        }
        return m;
    }();
    {
        auto p = processorOn(store);
        p->parameter(pan).setValueNotifyingHost(0.3f);
        blockWith(*p, juce::MidiBuffer{});
        blockWith(*p, sweep);
        CHECK(p->ccMoves() == 128);
        CHECK(p->ccIgnored() == 0);
    }
    REQUIRE(store.setPickup(true));
    CHECK(brutalis::SettingsStore{temp.file()}.picksUp());
    auto p = processorOn(store);
    p->parameter(pan).setValueNotifyingHost(0.3f);
    blockWith(*p, juce::MidiBuffer{});
    blockWith(*p, sweep);
    // Taken at 38, within half a step of 0.3: as the prototype's crossing pickup.
    CHECK(p->ccIgnored() == 38);
    CHECK(p->ccMoves() == 90);
    CHECK(sameBits(p->parameter(pan).getValue(), ccValue(pan, 127)));
    // The host moves it: picked up again.
    p->parameter(pan).setValueNotifyingHost(0.5f);
    blockWith(*p, cc(14, 0));
    CHECK(sameBits(p->parameter(pan).getValue(), 0.5f));
    CHECK(p->ccIgnored() == 39);
    // A learn takes its knob at once, pickup or not: the user is moving the
    // controller to learn it. CC 14 leaves Pan for the new knob.
    const auto target = unmappedRow();
    p->parameter(target).setValueNotifyingHost(0.3f);
    blockWith(*p, juce::MidiBuffer{});
    store.midiMap().arm(static_cast<std::int32_t>(target));
    blockWith(*p, cc(14, 127));
    CHECK(store.midiMap().ccOf(static_cast<std::int32_t>(target)) == 14);
    CHECK(sameBits(p->parameter(target).getValue(), ccValue(target, 127)));
    CHECK(p->ccIgnored() == 39);
}

TEST_CASE("MIDI control: the host hears of a CC's move from the message thread alone, once", "[plugin][midi]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    auto p = processorOn(store);
    std::atomic<bool> inBlock{false};
    HostEar ear;
    ear.inBlock = &inBlock;
    p->addListener(&ear);
    const auto ctrl = row("filter_control.cutoff");
    const auto reso = row("filter_control.resonance");
    juce::MidiBuffer m;
    m.addEvent(cc(74, 10), 5);
    m.addEvent(cc(74, 90), 300);
    m.addEvent(cc(71, 40), 400);
    inBlock.store(true);
    blockWith(*p, m);
    inBlock.store(false);
    CHECK(ear.heard.empty());
    p->messageTick();
    p->messageTick(); // nothing new
    p->removeListener(&ear);
    REQUIRE(ear.heard.size() == 2);
    std::map<std::size_t, float> heard;
    for (const auto& h : ear.heard)
    {
        CHECK_FALSE(h.inBlock);
        heard[static_cast<std::size_t>(h.index)] = h.value;
    }
    CHECK(sameBits(heard[ctrl], ccValue(ctrl, 90)));
    CHECK(sameBits(heard[reso], ccValue(reso, 40)));
}

TEST_CASE("MIDI control: nothing allocates in a block: CCs, learns, the bend, pickup", "[plugin][midi]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    REQUIRE(store.midiMap().assign(40, brutalis::midi::targetNumber(brutalis::midi::Target::bend)));
    auto p = processorOn(store);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    midi.ensureSize(4096);
    std::size_t allocations = 0;
    for (int b = 0; b < 64; ++b)
    {
        midi.clear();
        if (b == 0)
        {
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, std::uint8_t{100}), 10);
        }
        for (int i = 0; i < 64; ++i)
        {
            midi.addEvent(cc(65 + (i % 50), ((i * 7) + b) % 128, 1 + (i % 16)), i * 8);
        }
        midi.addEvent(cc(40, b % 128), 100);
        midi.addEvent(cc(20 + (b % 5), b), 200);
        if (b % 8 == 0)
        {
            store.midiMap().arm(static_cast<std::int32_t>(unmappedRow()));
        }
        (void)store.setPickup(b >= 32);
        {
            const anoesis::test::AllocationCounter counter;
            p->processBlock(buffer, midi);
            allocations += counter.count();
        }
    }
    CHECK(allocations == 0);
    CHECK(p->ccMoves() > 0);
}

TEST_CASE("MIDI control: threads: learns and moves on the audio threads, arming, forgetting, settings and the timer "
          "on others",
          "[plugin][midi]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    auto a = processorOn(store);
    auto b = processorOn(store);
    std::atomic<bool> done{false};
    const auto audio = [&](brutalis::PluginProcessor& p, int offset)
    {
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        int i = offset;
        while (!done.load(std::memory_order_acquire))
        {
            midi.clear();
            for (int k = 0; k < 16; ++k, ++i)
            {
                midi.addEvent(cc(2 + (i % 120), i % 128, 1 + (i % 16)), k * 30);
            }
            p.processBlock(buffer, midi);
        }
    };
    std::thread ta{[&] { audio(*a, 0); }};
    std::thread tb{[&] { audio(*b, 5); }};
    for (int i = 0; i < 200; ++i)
    {
        store.midiMap().arm(static_cast<std::int32_t>(static_cast<std::size_t>(i) % rows().size()));
        (void)store.forget(static_cast<std::int32_t>(static_cast<std::size_t>(i * 7) % rows().size()));
        a->messageTick();
        b->messageTick();
        if (i % 50 == 0)
        {
            (void)store.resetMidiMap();
            (void)store.setPickup((i % 100) == 0);
            (void)store.setRespondToCcs(true);
        }
        a->parameter(static_cast<std::size_t>(i) % rows().size()).setValueNotifyingHost(0.5f);
    }
    done.store(true, std::memory_order_release);
    ta.join();
    tb.join();
    for (const int c : brutalis::midi::engineCcs)
    {
        CHECK(store.midiMap().target(c) == io::CcMap::none);
    }
}

namespace
{

std::string microseconds(double seconds, int places)
{
    std::ostringstream s;
    s.setf(std::ios::fixed);
    s.precision(places);
    s << seconds * 1e6;
    return s.str();
}

double median(std::vector<double> v)
{
    std::ranges::sort(v);
    return v.empty() ? 0.0 : v[v.size() / 2];
}

} // namespace

TEST_CASE("MIDI control: the report: a block's CCs against the same moves as host points, the map's save",
          "[.][midi-control-report]")
{
    const MidiFolder temp;
    brutalis::SettingsStore store{temp.file()};
    auto viaCc = processorOn(store);
    auto viaHost = processorOn(store);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer start = heldNote();
    viaCc->processBlock(buffer, start);
    start = heldNote();
    viaHost->processBlock(buffer, start);

    // 64 CCs a block over the default map's knobs.
    const auto map = brutalis::midi::defaultCcs();
    constexpr int ccsPerBlock = 64;
    constexpr int runs = 2000;
    std::vector<double> ccTimes;
    std::vector<double> hostTimes;
    ccTimes.reserve(runs);
    hostTimes.reserve(runs);
    juce::MidiBuffer midi;
    juce::MidiBuffer none;
    midi.ensureSize(4096);
    using clock = std::chrono::steady_clock;
    // The host's side is prepared outside the timing: its rows and values.
    std::vector<std::size_t> mapRows;
    mapRows.reserve(map.size());
    for (const auto& e : map)
    {
        mapRows.push_back(row(e.id));
    }
    std::array<std::size_t, ccsPerBlock> pointRows{};
    std::array<float, ccsPerBlock> pointValues{};
    for (int b = 0; b < runs; ++b)
    {
        midi.clear();
        for (int i = 0; i < ccsPerBlock; ++i)
        {
            const auto k = static_cast<std::size_t>((i + b) % static_cast<int>(map.size()));
            const int value = ((i * 11) + b) % 128;
            midi.addEvent(cc(map[k].cc, value), i * 8);
            const auto at = static_cast<std::size_t>(i);
            pointRows.at(at) = mapRows[k];
            pointValues.at(at) = ccValue(mapRows[k], value);
        }
        const auto t0 = clock::now();
        viaCc->processBlock(buffer, midi);
        const auto t1 = clock::now();
        for (std::size_t i = 0; i < pointRows.size(); ++i)
        {
            viaHost->hostPoint(static_cast<int>(pointRows.at(i)), static_cast<int>(i) * 8, pointValues.at(i), 0);
            viaHost->parameter(pointRows.at(i)).setValue(pointValues.at(i));
        }
        none.clear();
        viaHost->processBlock(buffer, none);
        const auto t2 = clock::now();
        ccTimes.push_back(std::chrono::duration<double>(t1 - t0).count());
        hostTimes.push_back(std::chrono::duration<double>(t2 - t1).count());
        viaCc->messageTick();
    }
    const double perCc = (median(ccTimes) - median(hostTimes)) / ccsPerBlock;

    std::vector<double> saves;
    saves.reserve(50);
    for (int i = 0; i < 50; ++i)
    {
        const auto t0 = clock::now();
        REQUIRE(store.saveMidiMap());
        saves.push_back(std::chrono::duration<double>(clock::now() - t0).count());
    }
    std::vector<double> loads;
    loads.reserve(200);
    const auto text = brutalis::midi::mapText(store.midiMap());
    io::CcMap scratch{brutalis::midi::engineCcs};
    for (int i = 0; i < 200; ++i)
    {
        const auto t0 = clock::now();
        (void)brutalis::midi::loadMapText(scratch, text);
        loads.push_back(std::chrono::duration<double>(clock::now() - t0).count());
    }
    std::cout << "\n| Measure | Value |\n|---|---|\n"
              << "| Block of 512, 64 CCs (median of " << runs << ") | " << microseconds(median(ccTimes), 1) << " us |\n"
              << "| The same moves as host points | " << microseconds(median(hostTimes), 1) << " us |\n"
              << "| Per CC, the difference | " << microseconds(perCc, 3) << " us |\n"
              << "| The default map as text | " << text.size() << " bytes |\n"
              << "| Its load from text (median of 200) | " << microseconds(median(loads), 1) << " us |\n"
              << "| A save of the settings file (median of 50) | " << microseconds(median(saves), 0) << " us |\n"
              << "| The settings file | " << temp.file().getSize() << " bytes |\n";
    CHECK(viaCc->ccMoves() == static_cast<std::size_t>(runs) * ccsPerBlock);
}
