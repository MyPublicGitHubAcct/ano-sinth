// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "bridge_candidates.hpp"

#include "engine_midi.hpp"
#include "plugin_processor.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/test/uniform.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>

namespace anoesis::test::bridge
{

namespace
{

bool differs(float a, float b) noexcept
{
    return std::bit_cast<std::uint32_t>(a) != std::bit_cast<std::uint32_t>(b);
}

bool differs(double a, double b) noexcept
{
    return std::bit_cast<std::uint64_t>(a) != std::bit_cast<std::uint64_t>(b);
}

/// The line through (x0, y0) and (x1, y1) at x, in double, rounded once.
float onLine(double x0, double y0, double x1, double y1, double x) noexcept
{
    return static_cast<float>(y0 + ((y1 - y0) * (x - x0) / (x1 - x0)));
}

/// The play head a host gives for one block.
class HostPlayHead final : public juce::AudioPlayHead
{
public:
    [[nodiscard]] juce::Optional<PositionInfo> getPosition() const override
    {
        return info;
    }
    PositionInfo info;
};

lib::EngineEvent midiEvent(const lib::MidiMessage& m)
{
    lib::EngineEvent e;
    e.kind = lib::EventKind::midi;
    e.midi = m;
    return e;
}

std::vector<float> interleave(const std::vector<float>& left, const std::vector<float>& right)
{
    std::vector<float> out;
    out.reserve(left.size() * 2);
    for (std::size_t i = 0; i < left.size(); ++i)
    {
        out.push_back(left[i]);
        out.push_back(right[i]);
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// The host model.

float laneValue(const Lane& lane, int sample)
{
    const auto& p = lane.points;
    const auto next = std::ranges::upper_bound(p, sample, {}, &Breakpoint::sample);
    if (next == p.begin())
    {
        return lane.start;
    }
    const auto& a = *(next - 1);
    if (next == p.end() || a.sample == sample)
    {
        return a.value;
    }
    return onLine(a.sample, a.value, next->sample, next->value, sample);
}

void addJump(Lane& lane, int sample, float to)
{
    const float from = lane.points.empty() ? lane.start : lane.points.back().value;
    if (lane.points.empty() || lane.points.back().sample < sample - 1)
    {
        lane.points.push_back({.sample = sample - 1, .value = from});
    }
    lane.points.push_back({.sample = sample, .value = to});
}

void queuePoints(const Lane& lane, int start, int n, std::vector<Point>& out)
{
    const int last = start + n - 1;
    int previous = start - 1;
    bool lastSent = false;
    for (const auto& b : lane.points)
    {
        if (b.sample < start || b.sample > last)
        {
            continue;
        }
        out.push_back({.row = lane.row, .offset = b.sample - start, .value = b.value, .ramp = b.sample - previous});
        previous = b.sample;
        lastSent = b.sample == last;
    }
    // A slope through the block's end: its value at the last sample.
    const auto next = std::ranges::upper_bound(lane.points, last, {}, &Breakpoint::sample);
    const bool inside = next != lane.points.begin() && next != lane.points.end();
    if (inside && !lastSent && differs((next - 1)->value, next->value))
    {
        out.push_back({.row = lane.row, .offset = n - 1, .value = laneValue(lane, last), .ramp = last - previous});
    }
}

double bpmAt(const TempoMap& tempo, int sample)
{
    if (tempo.invalidFrom >= 0 && sample >= tempo.invalidFrom)
    {
        return 0.0;
    }
    const auto& nodes = tempo.nodes;
    const auto next = std::ranges::upper_bound(nodes, sample, {}, &TempoMap::Node::sample);
    if (next == nodes.begin())
    {
        return nodes.front().bpm;
    }
    const auto& a = *(next - 1);
    if (next == nodes.end())
    {
        return a.bpm;
    }
    const double t = static_cast<double>(sample - a.sample) / static_cast<double>(next->sample - a.sample);
    return a.bpm + ((next->bpm - a.bpm) * t);
}

std::size_t row(std::string_view id)
{
    const auto r = brutalis::rowIndex(id);
    if (!r.has_value())
    {
        throw std::invalid_argument(std::string{"no row "} + std::string{id});
    }
    return r.value_or(0);
}

// ---------------------------------------------------------------------------
// The processor.

BridgeProcessor::BridgeProcessor() : BridgeProcessor(Settings{}) {}

BridgeProcessor::BridgeProcessor(Settings settings, std::uint64_t seed)
    : juce::AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      config(settings),
      synth(std::make_unique<lib::Synth>(brutalis::sharedMinBlepTable(), seed)),
      binding(*this, brutalis::parameterSpecs()),
      outputs(brutalis::parameterTable()),
      feed(brutalis::PluginProcessor::defaultEventCapacity)
{
    outputs.applyDefaults(*synth);
    const auto& rows = brutalis::parameterTable().rows;
    normalised.reserve(rows.size());
    for (const auto& r : rows)
    {
        normalised.push_back(brutalis::normalisedOf(r, r.defaultValue));
    }
    pointed.assign(rows.size(), 0);
    points.reserve(config.pointCapacity);
    timeline.reserve(4 * config.pointCapacity);
    const auto fade = static_cast<std::size_t>(std::max(config.transport.fadeSamples, 0));
    fadeLeft.assign(fade, 0.0f);
    fadeRight.assign(fade, 0.0f);
    fadeAt = fade;
}

BridgeProcessor::~BridgeProcessor() = default;

void BridgeProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    synth->prepare(dsp::ProcessSpec{
        .sampleRate = static_cast<float>(sampleRate),
        .maxBlockSize = static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 1)),
        .numChannels = 2,
    });
    // prepare() puts the engine's tempo back to 120 BPM.
    hasLastBpm = false;
    wasPlaying = false;
    expectedTime.reset();
    clock = 0;
    fadeAt = fadeLeft.size();
}

void BridgeProcessor::reset()
{
    if (config.hostReset == HostReset::deferred)
    {
        resetPending.store(true, std::memory_order_release);
    }
}

void BridgeProcessor::resetEngine() noexcept
{
    (*synth).reset();
    // reset() puts the engine's tempo back to 120 BPM too.
    hasLastBpm = false;
    ++resetCount;
}

void BridgeProcessor::act(Action a)
{
    switch (a)
    {
    case Action::nothing:
        return;
    case Action::releaseNotes:
        for (std::uint8_t ch = 0; ch < 16; ++ch)
        {
            const lib::MidiMessage m{.kind = lib::MidiKind::controller, .channel = ch, .number = 123, .value = 0};
            feed.add(0, midiEvent(m));
        }
        return;
    case Action::crossfade:
    {
        // What was sounding, rendered ahead with no events, faded out over
        // the next fadeSamples while the reset engine starts.
        const std::array<float*, 2> ahead{fadeLeft.data(), fadeRight.data()};
        (*synth).process(dsp::AudioBlock{ahead.data(), ahead.size(), fadeLeft.size()}, {});
        fadeAt = 0;
        resetEngine();
        return;
    }
    case Action::reset:
        resetEngine();
        return;
    }
}

void BridgeProcessor::automationPoint(int parameterIndex, int sampleOffset, float value, int rampSamples)
{
    // Only the candidates that take the host's points.
    if (config.delivery == Delivery::blockStart || config.delivery == Delivery::blockRamp)
    {
        return;
    }
    if (parameterIndex < 0 || static_cast<std::size_t>(parameterIndex) >= pointed.size())
    {
        return;
    }
    if (points.size() == points.capacity())
    {
        ++dropped;
        return;
    }
    const auto r = static_cast<std::size_t>(parameterIndex);
    points.push_back({.row = r, .offset = sampleOffset, .value = value, .ramp = rampSamples});
    pointed[r] = 1;
}

void BridgeProcessor::receive(std::size_t r, float value)
{
    // Only a change of the host value: a row's default isn't always on the
    // host's grid (Mix A's 10 / 1.5), so the same host value sent again would
    // move the engine's value by a rounding.
    if (!differs(value, normalised[r]))
    {
        return;
    }
    normalised[r] = value;
    outputs.receive(r, brutalis::rowValueOf(brutalis::parameterTable().rows[r], value));
}

void BridgeProcessor::addMidi(const juce::MidiMessage& m, std::size_t at)
{
    if (const auto e = brutalis::toEngineMidi(m))
    {
        feed.add(at, midiEvent(*e));
    }
}

void BridgeProcessor::readHost(std::size_t n)
{
    std::optional<juce::AudioPlayHead::PositionInfo> position;
    if (const auto* head = getPlayHead())
    {
        if (const auto p = head->getPosition())
        {
            position = *p;
        }
    }
    const bool playing = position.has_value() && position->getIsPlaying();
    std::optional<std::int64_t> time;
    if (position.has_value())
    {
        if (const auto t = position->getTimeInSamples())
        {
            time = *t;
        }
    }

    // The transport: stopped to playing is a start; playing to stopped a
    // stop; a position that doesn't follow on while playing a loop (the host
    // looping, the position its loop's start) or else a locate.
    const bool moved = time.has_value() && expectedTime.has_value() && *time != *expectedTime;
    const bool start = playing && !wasPlaying;
    const bool stop = wasPlaying && !playing;
    const bool jump = playing && wasPlaying && moved;
    bool loop = false;
    if (jump && position->getIsLooping())
    {
        const auto ppq = position->getPpqPosition();
        const auto range = position->getLoopPoints();
        const auto bpm = position->getBpm();
        if (ppq.hasValue() && range.hasValue() && bpm.hasValue())
        {
            // Within half a sample of the loop's start.
            const double halfSample = 0.5 * *bpm / 60.0 / getSampleRate();
            loop = std::abs(*ppq - range->ppqStart) <= halfSample;
        }
    }
    wasPlaying = playing;
    expectedTime.reset();
    if (playing && time.has_value())
    {
        expectedTime = *time + static_cast<std::int64_t>(n);
    }
    const auto& rules = config.transport;
    if (start)
    {
        ++events.starts;
        act(rules.start);
    }
    if (stop)
    {
        ++events.stops;
        act(rules.stop);
    }
    if (jump && loop)
    {
        ++events.loops;
        act(rules.loop);
    }
    if (jump && !loop)
    {
        ++events.locates;
        act(rules.locate);
    }

    // The tempo, once a block.
    if (config.tempo == Tempo::none || !position.has_value())
    {
        return;
    }
    const auto bpm = position->getBpm();
    if (!bpm.hasValue())
    {
        return;
    }
    const bool send = config.tempo == Tempo::everyBlock || !hasLastBpm || differs(*bpm, lastBpm);
    if (send)
    {
        lib::EngineEvent e;
        e.kind = lib::EventKind::tempo;
        e.bpm = *bpm;
        feed.add(0, e);
        lastBpm = *bpm;
        hasLastBpm = true;
        ++tempoCount;
        ++tempoTotal;
    }
}

void BridgeProcessor::sendTimeline(const juce::MidiBuffer& midi, std::size_t n)
{
    // Each point, and along a slope every rampGrid-th absolute sample, from
    // the row's value as last sent.
    timeline.clear();
    std::uint32_t order = 0;
    const auto block = static_cast<int>(n);
    const auto grid = static_cast<std::int64_t>(std::max(config.rampGrid, 1));
    const auto push = [&](int at, std::size_t r, float v)
    {
        if (timeline.size() == timeline.capacity())
        {
            ++dropped;
            return;
        }
        timeline.push_back({.offset = at, .order = order++, .row = static_cast<std::uint32_t>(r), .value = v});
    };
    for (const auto& p : points)
    {
        // The value the section starts from: the row's last point, else its
        // value as last sent.
        float from = normalised[p.row];
        for (auto i = timeline.size(); i > 0; --i)
        {
            if (timeline[i - 1].row == p.row)
            {
                from = timeline[i - 1].value;
                break;
            }
        }
        const int begin = p.offset - p.ramp;
        const bool ramped = config.delivery == Delivery::ramps || config.delivery == Delivery::blockRamp;
        if (ramped && p.ramp > 1)
        {
            const auto firstAbs = static_cast<std::int64_t>(clock) + std::max(begin + 1, 0);
            auto t = static_cast<int>(((firstAbs + grid - 1) / grid * grid) - static_cast<std::int64_t>(clock));
            for (; t < p.offset && t < block; t += static_cast<int>(grid))
            {
                push(t, p.row, onLine(begin, from, p.offset, p.value, t));
            }
        }
        push(std::clamp(p.offset, 0, block - 1), p.row, p.value);
    }
    std::ranges::sort(timeline, [](const Timed& a, const Timed& b)
                      { return a.offset < b.offset || (a.offset == b.offset && a.order < b.order); });

    // In time, the MIDI between.
    auto m = midi.begin();
    std::size_t i = 0;
    while (i < timeline.size())
    {
        const int at = timeline[i].offset;
        for (; m != midi.end() && (*m).samplePosition < at; ++m)
        {
            addMidi((*m).getMessage(), static_cast<std::size_t>(std::max((*m).samplePosition, 0)));
        }
        for (; i < timeline.size() && timeline[i].offset == at; ++i)
        {
            receive(timeline[i].row, timeline[i].value);
        }
        parameterCount += outputs.send([&](const lib::EngineEvent& e) { feed.add(static_cast<std::size_t>(at), e); });
    }
    for (; m != midi.end(); ++m)
    {
        addMidi((*m).getMessage(), static_cast<std::size_t>(std::max((*m).samplePosition, 0)));
    }
}

void BridgeProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto n = static_cast<std::size_t>(buffer.getNumSamples());
    if (config.hostReset == HostReset::deferred && resetPending.exchange(false, std::memory_order_acquire))
    {
        resetEngine();
    }
    const std::array<float*, 2> channels{buffer.getWritePointer(0), buffer.getWritePointer(1)};
    feed.begin(*synth, dsp::AudioBlock{channels.data(), channels.size(), n});
    parameterCount = 0;
    tempoCount = 0;
    readHost(n);

    // The changed rows, at the block's start; a row with points this block
    // is carried by them instead. With blockRamp a continuous row's change
    // is a line across the block, a point at its last sample from the -1
    // before its first.
    const bool patched = config.delivery != Delivery::blockStart;
    const auto& rows = brutalis::parameterTable().rows;
    binding.drain(
        [&](interop::ParameterChange c)
        {
            const float host = binding.parameter(c.row).getValue();
            if (config.delivery == Delivery::blockRamp && rows[c.row].kind == interop::ParameterKind::continuous)
            {
                if (points.size() < points.capacity())
                {
                    points.push_back(
                        {.row = c.row, .offset = static_cast<int>(n) - 1, .value = host, .ramp = static_cast<int>(n)});
                }
                return;
            }
            if (!patched || pointed[c.row] == 0)
            {
                normalised[c.row] = host;
                outputs.receive(c.row, c.value);
            }
        });
    parameterCount += outputs.send([&](const lib::EngineEvent& e) { feed.add(0, e); });

    if (patched)
    {
        sendTimeline(midi, n);
    }
    else
    {
        for (const auto meta : midi)
        {
            addMidi(meta.getMessage(), static_cast<std::size_t>(std::max(meta.samplePosition, 0)));
        }
    }
    feed.finish();

    // A crossfade's tail, mixed in.
    for (std::size_t i = 0; i < n && fadeAt < fadeLeft.size(); ++i, ++fadeAt)
    {
        const float gain = 1.0f - ((static_cast<float>(fadeAt) + 0.5f) / static_cast<float>(fadeLeft.size()));
        channels[0][i] += gain * fadeLeft[fadeAt];
        channels[1][i] += gain * fadeRight[fadeAt];
    }

    for (const auto& p : points)
    {
        pointed[p.row] = 0;
    }
    points.clear();
    clock += n;
}

// ---------------------------------------------------------------------------
// Rendering.

namespace
{

/// The host: see render().
template <typename P>
std::vector<float> renderWith(P& p, const Session& s, int block, [[maybe_unused]] bool passPoints = true)
{
    p.setRateAndBufferSizeDetails(rate, block);
    p.prepareToPlay(rate, block);
    for (const auto& [r, v] : s.setup)
    {
        p.parameter(r).setValueNotifyingHost(v);
    }
    HostPlayHead head;
    p.setPlayHead(&head);

    std::vector<float> left(static_cast<std::size_t>(s.length));
    std::vector<float> right(static_cast<std::size_t>(s.length));
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    std::vector<Point> queue;
    queue.reserve(4096);
    bool playing = false;
    std::int64_t position = 0;
    std::size_t change = 0;
    std::size_t hostReset = 0;
    for (int start = 0; start < s.length;)
    {
        // The transport changes at this sample; the block ends at the next
        // change or host reset.
        while (change < s.transport.size() && s.transport[change].sample <= start)
        {
            playing = s.transport[change].playing;
            position = s.transport[change].position;
            ++change;
        }
        for (; hostReset < s.hostResets.size() && s.hostResets[hostReset] <= start; ++hostReset)
        {
            p.reset();
        }
        int n = std::min(block, s.length - start);
        if (change < s.transport.size())
        {
            n = std::min(n, s.transport[change].sample - start);
        }
        if (hostReset < s.hostResets.size())
        {
            n = std::min(n, s.hostResets[hostReset] - start);
        }

        // Automation: each lane's queue; every parameter set to its last
        // point, as JUCE's wrappers set it; every point passed on, as the
        // patched wrappers do.
        for (const auto& lane : s.lanes)
        {
            queue.clear();
            queuePoints(lane, start, n, queue);
            if (queue.empty())
            {
                continue;
            }
            if constexpr (requires { p.automationPoint(0, 0, 0.0f, 0); })
            {
                for (const auto& q : queue)
                {
                    p.automationPoint(static_cast<int>(q.row), q.offset, q.value, q.ramp);
                }
            }
            else if (passPoints)
            {
                // The plugin as built: what its shims pass on.
                for (const auto& q : queue)
                {
                    p.hostPoint(static_cast<int>(q.row), q.offset, q.value, q.ramp);
                }
            }
            p.parameter(lane.row).setValueNotifyingHost(queue.back().value);
        }

        auto& info = head.info;
        info = {};
        const double bpm = bpmAt(s.tempo, start);
        if (s.tempo.reported)
        {
            info.setBpm(bpm);
        }
        info.setIsPlaying(playing);
        info.setTimeInSamples(position);
        // The song position and the loop in quarter notes (a steady tempo).
        const double quarter = rate * 60.0 / bpm;
        info.setPpqPosition(static_cast<double>(position) / quarter);
        if (s.loop.has_value())
        {
            info.setIsLooping(true);
            info.setLoopPoints(juce::AudioPlayHead::LoopPoints{
                .ppqStart = static_cast<double>(s.loop->start) / quarter,
                .ppqEnd = static_cast<double>(s.loop->end) / quarter,
            });
        }

        buffer.setSize(2, n, false, false, true);
        midi.clear();
        midi.addEvents(s.midi, start, n, -start);
        p.processBlock(buffer, midi);
        std::copy_n(buffer.getReadPointer(0), n, left.begin() + start);
        std::copy_n(buffer.getReadPointer(1), n, right.begin() + start);
        if (playing)
        {
            position += n;
        }
        start += n;
    }
    p.setPlayHead(nullptr);
    return interleave(left, right);
}

} // namespace

std::vector<float> render(BridgeProcessor& p, const Session& s, int block)
{
    return renderWith(p, s, block);
}

std::vector<float> render(brutalis::PluginProcessor& p, const Session& s, int block, bool points)
{
    return renderWith(p, s, block, points);
}

std::vector<float> renderExact(const Session& s)
{
    const auto& table = brutalis::parameterTable();
    lib::Synth synth{brutalis::sharedMinBlepTable(), 1};
    brutalis::EngineOutputs outputs{table};
    outputs.applyDefaults(synth);
    for (const auto& [r, v] : s.setup)
    {
        outputs.receive(r, brutalis::rowValueOf(table.rows[r], v));
    }
    synth.prepare({
        .sampleRate = static_cast<float>(rate),
        .maxBlockSize = 512,
        .numChannels = 2,
    });

    std::vector<lib::EngineEvent> events;
    events.reserve(static_cast<std::size_t>(s.length) * (s.lanes.size() + 1));
    const auto add = [&](std::size_t at, lib::EngineEvent e)
    {
        e.offset = at;
        events.push_back(e);
    };
    // Each lane from its row's host value as the processor holds it (a
    // default doesn't always survive the round trip through 0-1: Mix A's).
    std::vector<float> last;
    last.reserve(s.lanes.size());
    for (const auto& lane : s.lanes)
    {
        const auto& r = table.rows[lane.row];
        last.push_back(brutalis::normalisedOf(r, r.defaultValue));
    }
    double lastBpm = 0.0;
    bool hasBpm = false;
    auto m = s.midi.begin();
    for (int t = 0; t < s.length; ++t)
    {
        const auto at = static_cast<std::size_t>(t);
        if (s.tempo.reported)
        {
            const double bpm = bpmAt(s.tempo, t);
            if (!hasBpm || differs(bpm, lastBpm))
            {
                lib::EngineEvent e;
                e.kind = lib::EventKind::tempo;
                e.bpm = bpm;
                add(at, e);
                lastBpm = bpm;
                hasBpm = true;
            }
        }
        for (std::size_t l = 0; l < s.lanes.size(); ++l)
        {
            const float v = laneValue(s.lanes[l], t);
            if (differs(v, last[l]))
            {
                last[l] = v;
                outputs.receive(s.lanes[l].row, brutalis::rowValueOf(table.rows[s.lanes[l].row], v));
            }
        }
        outputs.send([&](const lib::EngineEvent& e) { add(at, e); });
        for (; m != s.midi.end() && (*m).samplePosition == t; ++m)
        {
            if (const auto e = brutalis::toEngineMidi((*m).getMessage()))
            {
                add(at, midiEvent(*e));
            }
        }
    }

    std::vector<float> left(static_cast<std::size_t>(s.length));
    std::vector<float> right(static_cast<std::size_t>(s.length));
    const std::array<float*, 2> channels{left.data(), right.data()};
    const juce::ScopedNoDenormals noDenormals;
    synth.process(dsp::AudioBlock{channels.data(), channels.size(), left.size()}, events);
    return interleave(left, right);
}

double differenceDb(const std::vector<float>& a, const std::vector<float>& reference)
{
    double error = 0.0;
    double power = 0.0;
    for (std::size_t i = 0; i < std::min(a.size(), reference.size()); ++i)
    {
        const double d = static_cast<double>(a[i]) - static_cast<double>(reference[i]);
        error += d * d;
        power += static_cast<double>(reference[i]) * static_cast<double>(reference[i]);
    }
    if (error <= 0.0)
    {
        return -std::numeric_limits<double>::infinity();
    }
    return 10.0 * std::log10(error / std::max(power, 1e-30));
}

// ---------------------------------------------------------------------------
// Sessions.

Session heldChord(int length)
{
    Session s;
    s.length = length;
    const std::array keys{48, 55, 60, 64};
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        const int at = 200 + (static_cast<int>(i) * 131);
        s.midi.addEvent(juce::MidiMessage::noteOn(1, keys[i], static_cast<juce::uint8>(100)), at);
        s.midi.addEvent(juce::MidiMessage::noteOff(1, keys[i]), length - 6000);
    }
    return s;
}

Session sparseSession(std::uint32_t seed)
{
    auto s = heldChord();
    const std::array ids{
        "filter.a.cutoff", "filter.a.resonance", "main.volume",   "osc.a1.volume", "mix.a",
        "lfo.1.gain",      "osc.a1.pan",         "filter.a.type", "osc.a1.invert", "amp_env.a.sustain",
    };
    const auto& table = brutalis::parameterTable();
    std::mt19937 random{seed};
    const anoesis::test::UniformInt<int> when{.a = 1000, .b = s.length - 8000};
    const anoesis::test::UniformReal<float> value{.a = 0.0f, .b = 1.0f};
    for (const std::string_view id : ids)
    {
        const auto r = row(id);
        Lane lane{.row = r, .start = brutalis::normalisedOf(table.rows[r], table.rows[r].defaultValue)};
        std::array<int, 4> at{};
        std::ranges::generate(at, [&] { return when(random); });
        std::ranges::sort(at);
        // Resonance stays below self-oscillation (5 of 10): a self-oscillating
        // filter keeps the phase a moved jump gave it, which would measure the
        // filter, not the delivery.
        const float scale = id == std::string_view{"filter.a.resonance"} ? 0.5f : 1.0f;
        for (const int t : at)
        {
            if (lane.points.empty() || t > lane.points.back().sample + 1)
            {
                addJump(lane, t, scale * value(random));
            }
        }
        s.lanes.push_back(lane);
    }
    return s;
}

Session denseSession()
{
    auto s = heldChord();
    const auto& table = brutalis::parameterTable();
    // Cutoff A: a 3 Hz sine around 0.6, as the host's lines every 256 samples.
    Lane cutoff{.row = row("filter.a.cutoff"), .start = 0.6f};
    for (int t = 0; t <= s.length; t += 256)
    {
        const double phase = 2.0 * std::numbers::pi * 3.0 * static_cast<double>(t) / rate;
        cutoff.points.push_back({.sample = t, .value = static_cast<float>(0.6 + (0.25 * std::sin(phase)))});
    }
    s.lanes.push_back(cutoff);
    // Main Volume: a 1/32 gate at 128 BPM.
    const auto volumeRow = row("main.volume");
    Lane volume{.row = volumeRow, .start = brutalis::normalisedOf(table.rows[volumeRow], 10.0f)};
    const int step = static_cast<int>(rate * 60.0 / 128.0 / 8.0);
    bool high = true;
    for (int t = step; t < s.length; t += step)
    {
        high = !high;
        addJump(volume, t, high ? 1.0f : 0.3f);
    }
    s.lanes.push_back(volume);
    // Osc A1 Pan: one ramp from left to right across the render.
    Lane pan{.row = row("osc.a1.pan"), .start = 0.1f};
    pan.points.push_back({.sample = 0, .value = 0.1f});
    pan.points.push_back({.sample = s.length - 1, .value = 0.9f});
    s.lanes.push_back(pan);
    return s;
}

} // namespace anoesis::test::bridge
