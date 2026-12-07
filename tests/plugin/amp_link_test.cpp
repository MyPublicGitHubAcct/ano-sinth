// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The AmpEnv A/B link as decided (M1.9 task 7, stage 2;
// docs/interop/amp-envelope-link.md#as-built): the switch a patch cell;
// mirrored at each edit's source (the editor's drag, the host's value, its
// points, a CC), a load and a restore never; a drag in both gestures;
// turning on, each copied knob begin, set and end in a row; the host's
// automation mirrored, the host not told; a CC's partner told from the timer.

#include "link_candidates.hpp"
#include "lock_candidates.hpp"

#include "allocation_counter.hpp"
#include "amp_link.hpp"
#include "locking.hpp"
#include "parameter_table.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <utility>
#include <vector>

namespace ln = anoesis::test::link;
namespace lk = anoesis::test::locks;
namespace io = anoesis::interop;

namespace
{

constexpr int block = 64;
constexpr std::uint64_t seed = 7;

std::size_t row(std::string_view id)
{
    return brutalis::rowIndex(id).value_or(0);
}

bool sameBits(float a, float b)
{
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool sameRender(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::ranges::equal(a, b, [](float x, float y) { return sameBits(x, y); });
}

juce::MidiBuffer chord()
{
    juce::MidiBuffer m;
    for (const int key : {48, 55, 60, 64})
    {
        m.addEvent(juce::MidiMessage::noteOn(1, key, std::uint8_t{100}), 0);
    }
    return m;
}

juce::MidiBuffer cc(int number, int value, int at)
{
    juce::MidiBuffer m;
    m.addEvent(juce::MidiMessage::controllerEvent(1, number, value), at);
    return m;
}

/// The plugin as built, driven as the prototype's front end drives its
/// plugin: the same calls, the link in the plugin. What a host hears goes to
/// the sink, a change inside the host's own call dropped as JUCE's wrappers
/// drop it.
class Driver
{
public:
    explicit Driver(std::uint64_t s) : inst(s, block)
    {
        plugin().addListener(&listener);
    }
    ~Driver()
    {
        plugin().removeListener(&listener);
    }
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;
    Driver(Driver&&) = delete;
    Driver& operator=(Driver&&) = delete;

    [[nodiscard]] brutalis::PluginProcessor& plugin() const noexcept
    {
        return *inst.processor;
    }
    void attach(std::function<void(const ln::HostMessage&)> s)
    {
        sink = std::move(s);
    }
    void setLink(bool on) const
    {
        plugin().setAmpLink(on);
    }
    void beginDrag(std::size_t r) const
    {
        plugin().beginDrag(r);
    }
    void drag(std::size_t r, float v) const
    {
        plugin().drag(r, v);
    }
    void endDrag(std::size_t r) const
    {
        plugin().endDrag(r);
    }
    void hostSet(std::size_t r, float v)
    {
        auto& p = plugin().parameter(r);
        if (!juce::approximatelyEqual(p.getValue(), v))
        {
            hostCall = true;
            p.setValueNotifyingHost(v);
            hostCall = false;
        }
    }
    void hostPoints(std::size_t r, const std::vector<ln::Point>& points)
    {
        for (const auto& pt : points)
        {
            plugin().hostPoint(static_cast<int>(r), pt.offset, pt.value, pt.ramp);
        }
        hostSet(r, points.back().value);
    }
    void load(const io::Patch& p) const
    {
        plugin().load(p);
    }
    void process(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) const
    {
        plugin().processBlock(buffer, midi);
    }
    void tick() const
    {
        plugin().messageTick();
    }

private:
    class Listener final : public juce::AudioProcessorListener
    {
    public:
        explicit Listener(Driver& d) : driver(&d) {}
        void audioProcessorParameterChanged(juce::AudioProcessor* /*p*/, int index, float value) override
        {
            if (!driver->hostCall)
            {
                driver->send(
                    {.kind = ln::HostMessage::Kind::change, .row = static_cast<std::size_t>(index), .value = value});
            }
        }
        void audioProcessorChanged(juce::AudioProcessor* /*p*/, const ChangeDetails& /*d*/) override {}
        void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor* /*p*/, int index) override
        {
            driver->send({.kind = ln::HostMessage::Kind::begin, .row = static_cast<std::size_t>(index), .value = 0.0f});
        }
        void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor* /*p*/, int index) override
        {
            driver->send({.kind = ln::HostMessage::Kind::end, .row = static_cast<std::size_t>(index), .value = 0.0f});
        }

    private:
        Driver* driver;
    };

    void send(const ln::HostMessage& m) const
    {
        if (sink)
        {
            sink(m);
        }
    }

    lk::Instance inst;
    Listener listener{*this};
    std::function<void(const ln::HostMessage&)> sink;
    bool hostCall = false;
};

/// What a run gives: the audio, what the host heard, the rows' values.
struct Run
{
    std::vector<float> audio;
    std::vector<ln::HostMessage> heard;
    std::vector<float> rows;
};

template <class T>
void play(T& t, Run& out, int blocks, const juce::MidiBuffer& first = {})
{
    juce::AudioBuffer<float> buffer{2, block};
    for (int b = 0; b < blocks; ++b)
    {
        buffer.clear();
        juce::MidiBuffer midi = b == 0 ? first : juce::MidiBuffer{};
        t.process(buffer, midi);
        for (int i = 0; i < block; ++i)
        {
            out.audio.push_back(buffer.getSample(0, i));
            out.audio.push_back(buffer.getSample(1, i));
        }
    }
}

/// Every edit path in turn, linked, a chord held: the link turned on with A
/// shown and two of B's knobs apart; the host's lane on A's Sustain; CC 77
/// (A's Decay); the host setting B's Release; a drag of A's Attack; a load
/// with B's Attack and the switch locked; the host then setting A's Attack.
template <class T>
Run script(T& t)
{
    Run out;
    t.attach([&](const ln::HostMessage& m) { out.heard.push_back(m); });
    auto& p = t.plugin();
    t.hostSet(row("osc.b1.voices"), p.parameter(row("osc.a1.voices")).getValue());
    t.hostSet(row("amp_env.b.attack"), 0.45f);
    t.hostSet(row("amp_env.a.release"), 0.62f);
    play(t, out, 2, chord());
    t.setLink(true);
    t.tick();
    play(t, out, 2);
    for (int b = 0; b < 4; ++b)
    {
        const float base = 0.2f + (0.15f * static_cast<float>(b));
        t.hostPoints(row("amp_env.a.sustain"),
                     {{.offset = 11, .value = base, .ramp = 0}, {.offset = 43, .value = base + 0.1f, .ramp = 0}});
        play(t, out, 1);
    }
    t.tick();
    play(t, out, 1, cc(77, 90, 21));
    t.tick();
    t.hostSet(row("amp_env.b.release"), 0.71f);
    play(t, out, 2);
    t.beginDrag(row("amp_env.a.attack"));
    t.drag(row("amp_env.a.attack"), 0.2f);
    play(t, out, 1);
    t.drag(row("amp_env.a.attack"), 0.25f);
    t.endDrag(row("amp_env.a.attack"));
    play(t, out, 1);
    t.tick();

    auto locks = p.locks();
    locks.setRow(row("amp_env.b.attack"), true);
    locks.setCell(brutalis::linkCell, true);
    p.setLocks(locks);
    auto target = p.patch();
    target.rows[row("amp_env.a.attack")] = 0.9f;
    target.rows[row("amp_env.b.attack")] = 0.1f;
    target.rows[row("amp_env.a.decay")] = 0.15f;
    target.rows[row("amp_env.b.decay")] = 0.35f;
    target.cells[brutalis::linkCell] = 0.0f;
    t.load(target);
    play(t, out, 3);
    t.tick();
    t.hostSet(row("amp_env.a.attack"), 0.5f);
    play(t, out, 3);
    t.tick();
    for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
    {
        out.rows.push_back(p.parameter(r).getValue());
    }
    return out;
}

bool sameMessages(const std::vector<ln::HostMessage>& a, const std::vector<ln::HostMessage>& b)
{
    return a.size() == b.size() &&
           std::ranges::equal(a, b, [](const ln::HostMessage& x, const ln::HostMessage& y)
                              { return x.kind == y.kind && x.row == y.row && sameBits(x.value, y.value); });
}

/// Counts what the host hears per row: values and gestures.
struct Heard
{
    std::vector<int> changes = std::vector<int>(brutalis::parameterTable().rows.size(), 0);
    std::vector<int> begins = std::vector<int>(brutalis::parameterTable().rows.size(), 0);
    std::vector<int> ends = std::vector<int>(brutalis::parameterTable().rows.size(), 0);

    void operator()(const ln::HostMessage& m)
    {
        switch (m.kind)
        {
        case ln::HostMessage::Kind::begin:
            ++begins[m.row];
            break;
        case ln::HostMessage::Kind::change:
            ++changes[m.row];
            break;
        case ln::HostMessage::Kind::end:
            ++ends[m.row];
            break;
        }
    }
};

const ln::Settings decided{
    .host = ln::HostPath::mirrorSilent,
    .gesture = ln::Gesture::both,
    .equalise = ln::Equalise::editedKnob,
    .switchOn = ln::SwitchOn::gestures,
    .detect = ln::Detect::atSource,
};

} // namespace

TEST_CASE("AmpEnv link: four pairs, a patch cell off in the init patch, lockable on its own", "[plugin][link]")
{
    const auto pairs = brutalis::ampEnvelopePairs();
    REQUIRE(pairs.size() == ln::knobs);
    for (std::size_t k = 0; k < ln::knobs; ++k)
    {
        CHECK(pairs[k].first == ln::envelopeRows(0)[k]);
        CHECK(pairs[k].second == ln::envelopeRows(1)[k]);
        // Part A's rows first: the timer tells the host of A, then of B.
        CHECK(pairs[k].first < pairs[k].second);
    }
    CHECK(brutalis::linkCell == brutalis::destinationMenus + brutalis::miscMenus);
    CHECK(brutalis::patchCells == brutalis::linkCell + 1);
    CHECK(brutalis::cellName(brutalis::linkCell) == "amp_env.link");
    CHECK(sameBits(brutalis::initPatch().cells[brutalis::linkCell], 0.0f));
    const auto& layout = brutalis::lockLayout();
    REQUIRE(layout.cellNames.size() == brutalis::patchCells);
    CHECK(layout.cellNames[brutalis::linkCell] == "amp_env.link");
    for (const auto& g : layout.groups)
    {
        CAPTURE(g.name);
        CHECK(std::ranges::find(g.cells, brutalis::linkCell) == g.cells.end());
    }

    const lk::Instance inst{seed, block};
    auto& p = *inst.processor;
    CHECK_FALSE(p.ampLink());
    CHECK(sameBits(p.patch().cells[brutalis::linkCell], 0.0f));
    p.setAmpLink(true);
    CHECK(p.ampLink());
    CHECK(sameBits(p.patch().cells[brutalis::linkCell], 1.0f));
}

TEST_CASE("AmpEnv link: the plugin is the stage-1 prototype as decided, to the bit", "[plugin][link]")
{
    Run prototype;
    {
        ln::Front f{decided, seed, block};
        prototype = script(f);
    }
    Driver d{seed};
    const auto built = script(d);
    REQUIRE(prototype.audio.size() == built.audio.size());
    CHECK(sameRender(built.audio, prototype.audio));
    CHECK(sameMessages(built.heard, prototype.heard));
    CHECK(built.heard.size() > 10);
    REQUIRE(built.rows.size() == prototype.rows.size());
    for (std::size_t r = 0; r < built.rows.size(); ++r)
    {
        CAPTURE(brutalis::parameterTable().rows[r].id);
        CHECK(sameBits(built.rows[r], prototype.rows[r]));
    }
    // The load left B's locked Attack, then the host's edit equalised it;
    // the load's Decays stay apart.
    CHECK(sameBits(built.rows[row("amp_env.b.attack")], 0.5f));
    CHECK_FALSE(sameBits(built.rows[row("amp_env.a.decay")], built.rows[row("amp_env.b.decay")]));
    CHECK(d.plugin().ampLink()); // the locked switch kept its state
}

TEST_CASE("AmpEnv link: the host's lane on one part plays as both lanes, the host told nothing of the other",
          "[plugin][link]")
{
    const auto a = row("amp_env.a.sustain");
    const auto b = row("amp_env.b.sustain");
    const auto run = [&](bool linked)
    {
        Driver d{seed};
        Heard heard;
        d.attach([&](const ln::HostMessage& m) { heard(m); });
        Run out;
        d.hostSet(row("osc.b1.voices"), d.plugin().parameter(row("osc.a1.voices")).getValue());
        d.setLink(linked);
        play(d, out, 2, chord());
        for (int blk = 0; blk < 40; ++blk)
        {
            const float v = 0.1f + (0.02f * static_cast<float>(blk));
            const std::vector<ln::Point> points{
                {.offset = 5 + blk, .value = v, .ramp = 0},
                {.offset = 50, .value = v + 0.05f, .ramp = 16},
            };
            d.hostPoints(a, points);
            if (!linked)
            {
                d.hostPoints(b, points);
            }
            play(d, out, 1);
            if (blk % 25 == 24)
            {
                d.tick();
            }
        }
        d.tick();
        CHECK(sameBits(d.plugin().parameter(b).getValue(), d.plugin().parameter(a).getValue()));
        CHECK(heard.changes[a] == 0);
        CHECK(heard.changes[b] == 0);
        return out.audio;
    };
    const auto linked = run(true);
    const auto both = run(false);
    CHECK(sameRender(linked, both));
}

TEST_CASE("AmpEnv link: a CC on one part's knob plays as both parts' CCs, both told from the timer", "[plugin][link]")
{
    const auto a = row("amp_env.a.decay");
    const auto b = row("amp_env.b.decay");
    const auto run = [&](bool linked)
    {
        Driver d{seed};
        Heard heard;
        d.attach([&](const ln::HostMessage& m) { heard(m); });
        Run out;
        d.hostSet(row("osc.b1.voices"), d.plugin().parameter(row("osc.a1.voices")).getValue());
        d.setLink(linked);
        play(d, out, 1, chord());
        for (int blk = 0; blk < 12; ++blk)
        {
            auto midi = cc(77, 10 * blk, 3 + (5 * blk));
            if (!linked)
            {
                midi.addEvents(cc(81, 10 * blk, 3 + (5 * blk)), 0, -1, 0);
            }
            play(d, out, 1, midi);
            play(d, out, 2);
        }
        CHECK(heard.changes[a] == 0); // told from the timer only
        d.tick();
        CHECK(heard.changes[a] == 1);
        CHECK(heard.changes[b] == 1);
        CHECK(sameBits(d.plugin().parameter(b).getValue(), d.plugin().parameter(a).getValue()));
        return out.audio;
    };
    const auto linked = run(true);
    const auto both = run(false);
    CHECK(sameRender(linked, both));
}

TEST_CASE("AmpEnv link: turning on copies the part shown, each copied knob in a gesture of its own", "[plugin][link]")
{
    for (const std::size_t shown : {0U, 1U})
    {
        CAPTURE(shown);
        Driver d{seed};
        auto& p = d.plugin();
        const float attack = p.parameter(row("amp_env.a.attack")).getValue();
        d.hostSet(row("amp_env.b.attack"), 0.4f);
        d.hostSet(row("amp_env.a.release"), 0.7f);
        p.selectPart(shown);
        Heard heard;
        d.attach([&](const ln::HostMessage& m) { heard(m); });
        d.setLink(true);
        const auto from = shown == 0 ? 0U : 1U;
        for (std::size_t k = 0; k < ln::knobs; ++k)
        {
            const auto a = ln::envelopeRows(0)[k];
            const auto b = ln::envelopeRows(1)[k];
            CHECK(sameBits(p.parameter(a).getValue(), p.parameter(b).getValue()));
            const auto copied = ln::envelopeRows(1 - from)[k];
            const bool moved = k == 0 || k == 3; // Attack and Release were apart
            CHECK(heard.begins[copied] == (moved ? 1 : 0));
            CHECK(heard.changes[copied] == (moved ? 1 : 0));
            CHECK(heard.ends[copied] == (moved ? 1 : 0));
            CHECK(heard.changes[ln::envelopeRows(from)[k]] == 0);
        }
        CHECK(sameBits(p.parameter(row("amp_env.a.attack")).getValue(), shown == 0 ? attack : 0.4f));
        // Off with a pair apart (a load left it so): nothing moves, and the
        // host hears nothing.
        auto locks = p.locks();
        locks.setRow(row("amp_env.a.decay"), true);
        p.setLocks(locks);
        auto target = p.patch();
        target.rows[row("amp_env.b.decay")] = 0.27f;
        d.load(target);
        Run apart;
        play(d, apart, 1);
        const auto before = p.patch();
        Heard off;
        d.attach([&](const ln::HostMessage& m) { off(m); });
        // Off: both keep their values, and edits stop mirroring.
        d.setLink(false);
        CHECK(p.patch().rows == before.rows);
        CHECK(std::ranges::all_of(off.changes, [](int n) { return n == 0; }));
        CHECK(std::ranges::all_of(off.begins, [](int n) { return n == 0; }));
        CHECK(sameBits(p.parameter(row("amp_env.b.decay")).getValue(), 0.27f));
        d.hostSet(row("amp_env.a.decay"), 0.33f);
        Run out;
        play(d, out, 1);
        CHECK_FALSE(sameBits(p.parameter(row("amp_env.b.decay")).getValue(), 0.33f));
        CHECK(
            sameBits(p.parameter(row("amp_env.a.attack")).getValue(), p.parameter(row("amp_env.b.attack")).getValue()));
    }
}

TEST_CASE("AmpEnv link: the editor's drag opens and closes both gestures, both values told", "[plugin][link]")
{
    Driver d{seed};
    std::vector<ln::HostMessage> heard;
    d.attach([&](const ln::HostMessage& m) { heard.push_back(m); });
    d.setLink(true);
    const auto a = row("amp_env.a.release");
    const auto b = row("amp_env.b.release");
    d.beginDrag(b);
    d.drag(b, 0.3f);
    d.endDrag(b);
    using K = ln::HostMessage::Kind;
    const std::vector<ln::HostMessage> expected{
        {.kind = K::begin, .row = b, .value = 0.0f},  {.kind = K::begin, .row = a, .value = 0.0f},
        {.kind = K::change, .row = b, .value = 0.3f}, {.kind = K::change, .row = a, .value = 0.3f},
        {.kind = K::end, .row = b, .value = 0.0f},    {.kind = K::end, .row = a, .value = 0.0f},
    };
    CHECK(sameMessages(heard, expected));
    // A row of no pair drags alone.
    heard.clear();
    d.beginDrag(row("mix.a"));
    d.drag(row("mix.a"), 0.5f);
    d.endDrag(row("mix.a"));
    CHECK(heard.size() == 3);
}

TEST_CASE("AmpEnv link: a load mirrors nothing, the timer's included; the next edit equalises its own knob",
          "[plugin][link]")
{
    for (const bool audio : {true, false})
    {
        CAPTURE(audio);
        Driver d{seed};
        auto& p = d.plugin();
        const float attack = p.parameter(row("amp_env.b.attack")).getValue();
        d.setLink(true);
        auto locks = p.locks();
        locks.setRow(row("amp_env.b.attack"), true);
        p.setLocks(locks);
        auto target = p.patch();
        target.rows[row("amp_env.a.attack")] = 0.9f;
        target.rows[row("amp_env.a.decay")] = 0.6f;
        target.rows[row("amp_env.b.decay")] = 0.2f; // a preset stored apart
        d.load(target);
        Run out;
        if (audio)
        {
            play(d, out, 2);
        }
        else
        {
            // No block: the timer applies it, then a block drains it.
            d.tick();
            d.tick();
            d.tick();
            CHECK(p.loadsByTimer() == 1);
            play(d, out, 2);
        }
        CHECK(sameBits(p.parameter(row("amp_env.a.attack")).getValue(), 0.9f));
        CHECK(sameBits(p.parameter(row("amp_env.b.attack")).getValue(), attack));
        CHECK(sameBits(p.parameter(row("amp_env.a.decay")).getValue(), 0.6f));
        CHECK(sameBits(p.parameter(row("amp_env.b.decay")).getValue(), 0.2f));
        // An edit of A's Attack equalises the Attacks, not the Decays.
        d.hostSet(row("amp_env.a.attack"), 0.8f);
        play(d, out, 1);
        CHECK(sameBits(p.parameter(row("amp_env.b.attack")).getValue(), 0.8f));
        CHECK(sameBits(p.parameter(row("amp_env.b.decay")).getValue(), 0.2f));
    }
}

TEST_CASE("AmpEnv link: a load while unlinked leaves nothing behind to stop the next linked edit", "[plugin][link]")
{
    Driver d{seed};
    const auto& p = d.plugin();
    auto target = p.patch();
    target.rows[row("amp_env.a.attack")] = 0.7f;
    d.load(target);
    Run out;
    play(d, out, 1);
    REQUIRE(sameBits(p.parameter(row("amp_env.a.attack")).getValue(), 0.7f));
    d.setLink(true); // A shown: B's Attack takes 0.7
    play(d, out, 1);
    d.hostSet(row("amp_env.a.attack"), 0.3f);
    play(d, out, 1);
    CHECK(sameBits(p.parameter(row("amp_env.b.attack")).getValue(), 0.3f));
}

TEST_CASE("AmpEnv link: the switch in the session and the patch, never copying on a load", "[plugin][link]")
{
    juce::MemoryBlock saved;
    {
        Driver d{seed};
        d.hostSet(row("amp_env.b.sustain"), 0.25f);
        d.setLink(true); // A shown: B's Sustain takes A's
        // Apart while linked, as a load with a locked row leaves them.
        auto locks = d.plugin().locks();
        locks.setRow(row("amp_env.a.sustain"), true);
        d.plugin().setLocks(locks);
        auto target = d.plugin().patch();
        target.rows[row("amp_env.b.sustain")] = 0.15f;
        d.load(target);
        Run out;
        play(d, out, 1);
        REQUIRE(d.plugin().ampLink());
        REQUIRE(sameBits(d.plugin().parameter(row("amp_env.b.sustain")).getValue(), 0.15f));
        d.plugin().getStateInformation(saved);
    }
    {
        // A restore mirrors nothing: the pair stays apart, linked.
        Driver d{seed};
        d.plugin().setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
        Run out;
        play(d, out, 2);
        CHECK(d.plugin().ampLink());
        CHECK(d.plugin().lastLoad().unknown == 0);
        CHECK(sameBits(d.plugin().parameter(row("amp_env.b.sustain")).getValue(), 0.15f));
        CHECK_FALSE(sameBits(d.plugin().parameter(row("amp_env.a.sustain")).getValue(), 0.15f));
        // Restored unlinked from a session saved unlinked.
        d.setLink(false);
        juce::MemoryBlock off;
        d.plugin().getStateInformation(off);
        const Driver e{seed};
        e.setLink(true);
        e.plugin().setStateInformation(off.getData(), static_cast<int>(off.getSize()));
        CHECK_FALSE(e.plugin().ampLink());
    }
    {
        // A load sets the switch as stored, copying nothing.
        Driver d{seed};
        const float attack = d.plugin().parameter(row("amp_env.a.attack")).getValue();
        d.hostSet(row("amp_env.b.attack"), 0.4f);
        Run out;
        play(d, out, 1);
        auto target = d.plugin().patch();
        target.cells[brutalis::linkCell] = 1.0f;
        d.load(target);
        play(d, out, 1);
        CHECK(d.plugin().ampLink());
        CHECK(sameBits(d.plugin().parameter(row("amp_env.b.attack")).getValue(), 0.4f));
        CHECK(sameBits(d.plugin().parameter(row("amp_env.a.attack")).getValue(), attack));
        // A short patch (an older preset's, without the cell) keeps it.
        target.cells.resize(brutalis::linkCell);
        d.load(target);
        play(d, out, 1);
        CHECK(d.plugin().ampLink());
    }
}

TEST_CASE("AmpEnv link: mirroring allocates nothing on the audio thread", "[plugin][link]")
{
    Driver d{seed};
    d.setLink(true);
    Run out;
    out.audio.reserve(static_cast<std::size_t>(block) * 256);
    play(d, out, 2, chord());
    std::size_t allocations = 0;
    {
        juce::AudioBuffer<float> buffer{2, block};
        juce::MidiBuffer midi = cc(78, 64, 9);
        midi.ensureSize(1024);
        for (int b = 0; b < 32; ++b)
        {
            d.plugin().hostPoint(static_cast<int>(row("amp_env.b.release")), 7, 0.01f * static_cast<float>(b), 0);
            d.plugin().parameter(row("amp_env.a.attack")).setValue(0.02f * static_cast<float>(b));
            buffer.clear();
            const anoesis::test::AllocationCounter counter;
            d.plugin().processBlock(buffer, midi);
            allocations += counter.count();
        }
    }
    CHECK(allocations == 0);
    CHECK(sameBits(d.plugin().parameter(row("amp_env.b.attack")).getValue(),
                   d.plugin().parameter(row("amp_env.a.attack")).getValue()));
    CHECK(sameBits(d.plugin().parameter(row("amp_env.b.sustain")).getValue(),
                   d.plugin().parameter(row("amp_env.a.sustain")).getValue()));
}
