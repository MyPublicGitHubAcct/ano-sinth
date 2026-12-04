// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include <anoesis/dsp/engine/global_sources.hpp>

#include <anoesis/dsp/filters/keytrack.hpp>
#include <anoesis/dsp/math/pitch.hpp>
#include <anoesis/dsp/modulation/source_bound.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace anoesis::dsp::engine
{

namespace
{

using modulation::Source;
using modulation::Target;

constexpr std::array envelopeSources{Source::ampEnvA, Source::ampEnvB, Source::modEnv1, Source::modEnv2};
constexpr std::array controllerSources{Source::modWheel, Source::aftertouch, Source::stepVelocity};
constexpr std::array lfoSources{Source::lfo1, Source::lfo2};
/// A new note's values arrive over this long.
constexpr float moveSeconds = 0.005f;

[[nodiscard]] constexpr std::size_t index(Source s) noexcept
{
    return static_cast<std::size_t>(s);
}

[[nodiscard]] bool sameSettings(const modulation::ModEnvelopeSettings& a,
                                const modulation::ModEnvelopeSettings& b) noexcept
{
    const auto same = [](float x, float y)
    {
        return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
    };
    return same(a.attack, b.attack) && same(a.decay, b.decay) && same(a.sustain, b.sustain) &&
           same(a.release, b.release);
}

[[nodiscard]] modulation::ModEnvelopeSettings settingsOf(const Adsr& e) noexcept
{
    return {
        .attack = e.attackSeconds(),
        .decay = e.decaySeconds(),
        .sustain = e.sustainLevel(),
        .release = e.releaseSeconds(),
    };
}

[[nodiscard]] const modulation::ControllerRamp& rampOf(const modulation::ChannelControllers& c, std::size_t i) noexcept
{
    if (i == 0)
    {
        return c.modWheel;
    }
    return i == 1 ? c.aftertouch : c.stepVelocity;
}

} // namespace

GlobalSources::GlobalSources(std::uint64_t seed) noexcept
{
    for (std::size_t k = 0; k < copies.size(); ++k)
    {
        copies[k].setSeed(seed ^ (0x510E527FADE682D1U * (k + 1)));
    }
}

void GlobalSources::prepare(const ProcessSpec& spec) noexcept
{
    sampleRate = static_cast<double>(spec.sampleRate);
    fadeSegments = modulation::routeCrossfadeSegments(spec.sampleRate);
    for (auto& e : envelopes)
    {
        e.prepare(spec);
    }
    for (auto& l : copies)
    {
        l.prepare(spec);
    }
    for (auto& b : bends)
    {
        b.prepare(sampleRate);
    }
    reset();
}

void GlobalSources::reset() noexcept
{
    for (auto& e : envelopes)
    {
        e.reset();
    }
    for (auto& l : copies)
    {
        l.reset();
    }
    for (auto& b : bends)
    {
        b.reset();
    }
    now = 0;
    routes = {};
    fadeFrom = {};
    hasCompiled = false;
    fading = false;
    fadeIndex = 0;
    freeLast = {};
    copyLast = {};
    gainSums = {};
    live = {};
    down = {};
    kept = {};
    downCount = 0;
    keptCount = 0;
    pedals = {};
    stackSize = 0;
    open = false;
    anyNote = false;
    monoKey = -1;
    note = 69.0f;
    velocity = 1.0f;
    lastChannel = 0;
    movedAt = 0;
    pitchLength = 0;
    controllerLength = 0;
    fromVelocity = 1.0f;
    fromPitch = 69.0f;
    fromControllers = {};
    controllerMoves = {};
}

void GlobalSources::setPortamento(float seconds) noexcept
{
    portamento = std::isfinite(seconds) ? std::max(seconds, 0.0f) : 0.0f;
}

void GlobalSources::setSlide(bool on) noexcept
{
    slide = on;
}

void GlobalSources::setBendRange(float semitones) noexcept
{
    for (auto& b : bends)
    {
        b.setRange(semitones);
    }
}

void GlobalSources::setMasterTune(float referenceHz) noexcept
{
    tune = masterTuneSemitones(referenceHz);
}

void GlobalSources::leaveFree(std::size_t lfo, const Lfo& instance) noexcept
{
    copies[lfo] = instance;
    copyLast[lfo] = freeLast[lfo];
}

std::size_t GlobalSources::process(const State& state, std::uint64_t time, std::size_t n,
                                   std::span<const VoiceEvent> notes, std::span<GlobalSums> out) noexcept
{
    now = time;
    const bool idle = isIdle(state);
    std::size_t done = 0;
    std::size_t written = 0;
    std::size_t e = 0;
    while (true)
    {
        for (; e < notes.size() && notes[e].offset <= done; ++e)
        {
            onNote(state, notes[e]);
        }
        if (done >= n)
        {
            break;
        }
        auto to = e < notes.size() ? std::min(n, notes[e].offset) : n;
        if (!idle)
        {
            const auto position = static_cast<std::size_t>(now % gridSamples);
            if (position == 0 && written < out.size())
            {
                out[written] = evaluate(state, done);
                ++written;
            }
            to = std::min(to, done + gridSamples - position);
        }
        advance(state, to - done);
        done = to;
    }
    if (idle)
    {
        written = std::min(gridPoints(time, n), out.size());
        std::ranges::fill(out.first(written), GlobalSums{});
    }
    return written;
}

// --- The notes -------------------------------------------------------------------------------

void GlobalSources::onNote(const State& state, const VoiceEvent& e) noexcept
{
    const auto channel = static_cast<std::size_t>(std::clamp(e.channel, 0, static_cast<int>(channelCount) - 1));
    const int key = std::clamp(e.value, 0, static_cast<int>(keyCount) - 1);
    switch (e.kind)
    {
    case VoiceEventKind::noteOn:
        noteOn(state, key, channel, static_cast<float>(std::clamp(e.velocity, 1, 127)) / 127.0f);
        break;
    case VoiceEventKind::noteOff:
        noteOff(state, key, channel);
        break;
    case VoiceEventKind::pedal:
        setPedal(channel, e.value >= 64);
        break;
    case VoiceEventKind::pitchBend:
        bends[channel].setValue(now, e.value);
        break;
    case VoiceEventKind::monoLegato:
        setMonoLegato(e.value != 0);
        break;
    case VoiceEventKind::polyphony:
        break;
    }
    gateTo(state, downCount + keptCount > 0);
}

void GlobalSources::setKey(Keys& keys, std::size_t& count, int key, std::size_t channel, bool on) noexcept
{
    auto& k = keys[static_cast<std::size_t>(key)];
    const auto bit = 1U << channel;
    const auto before = static_cast<unsigned>(k);
    const auto after = on ? before | bit : before & ~bit;
    if (after != before)
    {
        count = on ? count + 1 : count - 1;
    }
    k = static_cast<std::uint16_t>(after);
}

void GlobalSources::setPedal(std::size_t channel, bool isDown) noexcept
{
    pedals[channel] = isDown;
    for (std::size_t key = 0; key < keyCount && !isDown && keptCount > 0; ++key)
    {
        setKey(kept, keptCount, static_cast<int>(key), channel, false);
    }
}

void GlobalSources::setMonoLegato(bool on) noexcept
{
    if (on == mono)
    {
        return;
    }
    mono = on; // every sounding note is released
    down = {};
    kept = {};
    downCount = 0;
    keptCount = 0;
    stackSize = 0;
    monoKey = -1;
}

void GlobalSources::removeFromStack(std::uint16_t id) noexcept
{
    const auto held = std::span{stack}.first(stackSize);
    const auto it = std::ranges::find(held, id);
    if (it != held.end())
    {
        std::copy(it + 1, held.end(), it);
        --stackSize;
    }
}

void GlobalSources::noteOn(const State& state, int key, std::size_t channel, float newVelocity) noexcept
{
    const bool legato = mono && downCount + keptCount > 0;
    const bool another = mono ? legato : downCount > 0;
    setKey(down, downCount, key, channel, true);
    setKey(kept, keptCount, key, channel, false);
    if (mono)
    {
        const auto id = static_cast<std::uint16_t>((channel * keyCount) + static_cast<std::size_t>(key));
        removeFromStack(id);
        stack[stackSize] = id;
        ++stackSize;
        if (legato && key == monoKey)
        {
            return; // the note that sounds, pressed again
        }
        monoKey = key;
    }
    moveTo(state, key, channel, newVelocity, slide || another);
}

void GlobalSources::noteOff(const State& state, int key, std::size_t channel) noexcept
{
    const auto before = downCount;
    setKey(down, downCount, key, channel, false);
    if (downCount < before && pedals[channel])
    {
        setKey(kept, keptCount, key, channel, true);
    }
    if (!mono)
    {
        return;
    }
    removeFromStack(static_cast<std::uint16_t>((channel * keyCount) + static_cast<std::size_t>(key)));
    if (stackSize == 0)
    {
        return;
    }
    const std::size_t back = stack[stackSize - 1];
    const auto backKey = static_cast<int>(back % keyCount);
    const auto backChannel = back / keyCount;
    if (backKey != monoKey || backChannel != lastChannel)
    {
        monoKey = backKey;
        moveTo(state, backKey, backChannel, velocityNow(), true); // its velocity stays
    }
}

void GlobalSources::moveTo(const State& state, int key, std::size_t channel, float newVelocity, bool glides) noexcept
{
    const auto samples = [this](float seconds)
    {
        return anyNote ? static_cast<std::uint64_t>(std::llround(static_cast<double>(seconds) * sampleRate))
                       : std::uint64_t{0};
    };
    for (std::size_t i = 0; i < controllerCount; ++i)
    {
        // Only what a route reads moves (a controller no route reads may
        // already stand at a later sample).
        const bool read = wanted(controllerSources[i]);
        fromControllers[i] = read ? controllerNow(state, i) : 0.0f;
        controllerMoves[i] = read;
    }
    const float beforeVelocity = velocityNow();
    fromPitch = pitchNow();
    fromVelocity = beforeVelocity;
    movedAt = now;
    controllerLength = samples(moveSeconds);
    pitchLength = samples(glides && portamento > 0.0f ? portamento : moveSeconds);
    velocity = newVelocity;
    note = static_cast<float>(key);
    lastChannel = channel;
    anyNote = true;
}

float GlobalSources::moved(float before, float after, std::uint64_t length) const noexcept
{
    if (now >= movedAt + length)
    {
        return after;
    }
    const float t = static_cast<float>(now - movedAt) / static_cast<float>(length);
    const float step = (after - before) * t; // its own statement: rounded before the sum
    return before + step;
}

float GlobalSources::velocityNow() const noexcept
{
    return moved(fromVelocity, velocity, pitchLength);
}

float GlobalSources::pitchNow() const noexcept
{
    return moved(fromPitch, note + bends[lastChannel].semitonesAt(now), pitchLength);
}

float GlobalSources::controllerNow(const State& state, std::size_t i) const noexcept
{
    const float value = rampOf(state.controllers[lastChannel], i).valueAt(now);
    return controllerMoves[i] ? moved(fromControllers[i], value, controllerLength) : value;
}

void GlobalSources::gateTo(const State& state, bool isOpen) noexcept
{
    if (isOpen == open)
    {
        return;
    }
    open = isOpen;
    for (std::size_t e = 0; e < envelopes.size(); ++e)
    {
        if (live[index(envelopeSources[e])])
        {
            envelopes[e].apply(open ? AdsrGate::on : AdsrGate::off);
        }
    }
    for (std::size_t k = 0; k < copies.size() && open; ++k)
    {
        if (live[index(lfoSources[k])] && !state.context->lfos[k].free)
        {
            copies[k].retrigger();
        }
    }
}

// --- The sources -----------------------------------------------------------------------------

bool GlobalSources::wanted(Source s) const noexcept
{
    return routes.uses(s) || (fading && fadeFrom.uses(s));
}

bool GlobalSources::isIdle(const State& state) const noexcept
{
    return hasCompiled && compiledVersion == state.context->patch->version() && routes.empty() && !fading;
}

void GlobalSources::updateRoutes(const modulation::Patch& patch) noexcept
{
    if (fading)
    {
        ++fadeIndex;
        if (fadeIndex < fadeSegments)
        {
            return; // a further change waits for its end
        }
        fading = false;
    }
    if (hasCompiled && compiledVersion == patch.version())
    {
        return;
    }
    const auto before = routes;
    routes = modulation::compileGlobal(patch.slots());
    compiledVersion = patch.version();
    if (hasCompiled && !modulation::sameRoutes(before, routes))
    {
        fadeFrom = before;
        fading = true;
        fadeIndex = 0;
    }
    hasCompiled = true;
}

void GlobalSources::startAndStop(const State& state) noexcept
{
    for (std::size_t e = 0; e < envelopes.size(); ++e)
    {
        const bool want = wanted(envelopeSources[e]);
        auto& running = live[index(envelopeSources[e])];
        const bool starts = want && !running;
        running = want;
        if (!want)
        {
            continue;
        }
        if (starts)
        {
            envelopes[e].reset(); // from its note-on state
        }
        const auto settings = e < 2 ? settingsOf(*state.ampEnvelopes[e]) : state.context->modEnvelopes[e - 2];
        if (starts || !sameSettings(settings, applied[e]))
        {
            envelopes[e].setAttack(settings.attack);
            envelopes[e].setDecay(settings.decay);
            envelopes[e].setSustain(settings.sustain);
            envelopes[e].setRelease(settings.release);
            applied[e] = settings;
        }
        if (starts && open)
        {
            envelopes[e].gateOn();
        }
    }
    for (std::size_t k = 0; k < copies.size(); ++k)
    {
        const auto& lfo = state.context->lfos[k];
        const bool want = wanted(lfoSources[k]);
        auto& running = live[index(lfoSources[k])];
        if (want && !running && !lfo.free)
        {
            copies[k].setWaveform(lfo.waveform);
            copies[k].restart();
            copyLast[k] = 0.0f;
        }
        running = want;
    }
}

void GlobalSources::advance(const State& state, std::size_t n) noexcept
{
    std::array<float, 64> y{};
    while (n > 0)
    {
        const auto m = std::min(n, y.size());
        const auto part = std::span{y}.first(m);
        for (std::size_t k = 0; k < copies.size(); ++k)
        {
            (*state.freeLfos)[k].process(part);
            freeLast[k] = part.back();
            if (live[index(lfoSources[k])] && !state.context->lfos[k].free)
            {
                copies[k].process(part);
                copyLast[k] = part.back();
            }
        }
        for (std::size_t e = 0; e < envelopes.size(); ++e)
        {
            if (live[index(envelopeSources[e])])
            {
                envelopes[e].process(part);
            }
        }
        now += m;
        n -= m;
    }
}

modulation::SourceValues GlobalSources::valuesNow(const State& state, std::size_t ahead) const noexcept
{
    modulation::SourceValues v{};
    v[index(Source::velocity)] = velocityNow();
    v[index(Source::keytrack)] = keytrackSource(pitchNow() + tune);
    for (std::size_t i = 0; i < controllerCount; ++i)
    {
        v[index(controllerSources[i])] = controllerNow(state, i);
    }
    for (std::size_t e = 0; e < envelopes.size(); ++e)
    {
        const auto s = index(envelopeSources[e]);
        v[s] = live[s] ? envelopes[e].level() : 0.0f;
    }
    for (std::size_t k = 0; k < copies.size(); ++k)
    {
        const auto s = index(lfoSources[k]);
        const float wave = state.context->lfos[k].free ? freeLast[k] : copyLast[k];
        const float gain = state.context->lfoGains[k]->valueAfter(ahead) + gainSums[k];
        const float g = std::clamp(gain, 0.0f, 10.0f) / 10.0f;
        const float o = std::clamp(state.context->lfoOffsets[k]->valueAfter(ahead), -10.0f, 10.0f) / 10.0f;
        v[s] = live[s] ? modulation::lfoSourceValue(wave, g, o) : 0.0f;
    }
    return v;
}

GlobalSums GlobalSources::evaluate(const State& state, std::size_t ahead) noexcept
{
    updateRoutes(*state.context->patch);
    GlobalSums g;
    if (routes.empty() && !fading)
    {
        live = {};
        gainSums = {};
        return g;
    }
    startAndStop(state);
    const auto values = valuesNow(state, ahead);
    modulation::Sums sums{};
    modulation::accumulate(routes, values, sums);
    if (fading)
    {
        modulation::Sums old{};
        modulation::accumulate(fadeFrom, values, old);
        modulation::blend(sums, old, static_cast<float>(fadeIndex + 1) / static_cast<float>(fadeSegments));
    }
    for (std::size_t k = 0; k < copies.size(); ++k)
    {
        const auto& lfo = state.context->lfos[k];
        gainSums[k] = sums.at(Target::lfoGain, k);
        const float rate = sums.at(Target::lfoRate, k);
        if (!live[index(lfoSources[k])] || lfo.free)
        {
            continue;
        }
        copies[k].setWaveform(lfo.waveform);
        if (lfo.syncIncrement != 0)
        {
            copies[k].setPhaseIncrement(modulation::syncedLfoIncrement(lfo.syncIncrement, rate));
        }
        else
        {
            copies[k].setFrequency(modulation::lfoRateHz(lfo.rate + rate));
        }
    }
    for (std::size_t t = 0; t < globalTargets.size(); ++t)
    {
        g.on[t] = routes.routesTo(globalTargets[t], 0) || (fading && fadeFrom.routesTo(globalTargets[t], 0));
        g.sums[t] = sums.at(globalTargets[t], 0);
    }
    return g;
}

} // namespace anoesis::dsp::engine
