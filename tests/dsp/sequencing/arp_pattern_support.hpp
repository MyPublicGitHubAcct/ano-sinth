// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Support for the arpeggiator pattern's stage-1 tests and report (M1.6 task
// 2; docs/dsp/arpeggiator-pattern.md): key scripts at absolute samples, the
// pattern on its own, and the stand-in clock rendered through the real
// VoiceAllocator on dsp::Voice at any host block size.

#pragma once

#include "arp_pattern_candidates.hpp"

#include "../oscillators/oscillator_support.hpp"
#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis/dsp/voice/voice_allocator.hpp>

#include <anoesis/test/buffer.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace anoesis::test::arp_pattern
{

inline constexpr float rate = 48000.0f;

/// A step every 6000 samples (1/16 at 120 BPM), Gate 50%.
inline constexpr Timing defaultTiming;

/// A key event at an absolute sample.
struct ScriptKey
{
    std::uint64_t at = 0;
    bool on = true;
    int key = 60;
    int velocity = 100;
};

inline ScriptKey press(std::uint64_t at, int key, int velocity = 100)
{
    return {.at = at, .on = true, .key = key, .velocity = velocity};
}
inline ScriptKey lift(std::uint64_t at, int key)
{
    return {.at = at, .on = false, .key = key};
}

/// The keys of a chord pressed (or lifted) at one sample, in this order.
inline std::vector<ScriptKey> chordOn(std::uint64_t at, std::initializer_list<int> keys)
{
    std::vector<ScriptKey> out;
    for (const int k : keys)
    {
        out.push_back(press(at, k));
    }
    return out;
}
inline std::vector<ScriptKey> chordOff(std::uint64_t at, std::initializer_list<int> keys)
{
    std::vector<ScriptKey> out;
    for (const int k : keys)
    {
        out.push_back(lift(at, k));
    }
    return out;
}
inline void append(std::vector<ScriptKey>& to, const std::vector<ScriptKey>& more)
{
    to.insert(to.end(), more.begin(), more.end());
}
/// Sorted by sample, keeping the script's order within a sample.
inline void sortScript(std::vector<ScriptKey>& script)
{
    std::ranges::stable_sort(script, {}, &ScriptKey::at);
}

/// A note name, C-1 = 0 (docs/dsp/levels-and-pitch.md): C3 is 48.
inline std::string noteName(int key)
{
    if (key < 0)
    {
        return "-";
    }
    static constexpr std::array<const char*, 12> names{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return std::string{names[static_cast<std::size_t>(key % 12)]} + std::to_string((key / 12) - 1);
}

// --- The pattern on its own ----------------------------------------------------------------------

/// The keys of `steps` steps from a fixed set (pressed in the order given):
/// each step's first note, or -1 for a rest.
inline std::vector<int> play(const Settings& s, std::initializer_list<int> keys, std::size_t steps,
                             std::uint64_t seed = 1)
{
    HeldNotes held;
    for (const int k : keys)
    {
        held.press(k, 100);
    }
    Pattern pattern{seed};
    pattern.reset();
    StepNotes notes;
    std::vector<int> out;
    for (std::size_t i = 0; i < steps; ++i)
    {
        pattern.next(held, s, notes);
        out.push_back(notes.count == 0 ? -1 : notes.notes[0].key);
    }
    return out;
}

inline std::string names(const std::vector<int>& keys, std::size_t from = 0, std::size_t to = 1000000)
{
    std::string out;
    for (std::size_t i = from; i < std::min(to, keys.size()); ++i)
    {
        out += (i == from ? "" : " ") + noteName(keys[i]);
    }
    return out;
}

// --- The clock, into the allocator ---------------------------------------------------------------

using Voice = dsp::Voice<dsp::minBlepTaps>;
using Allocator = dsp::VoiceAllocator<Voice>;

/// A sine with an instant attack, sustain 1 and a 5 ms release on Osc A1,
/// both filters bypassed: each note a rectangle (the inventory's setup for
/// the demo, AR's common setup), so a note's onset and end are exact.
inline void sinePatch(Voice& v)
{
    for (std::size_t s = 0; s < Voice::slotCount; ++s)
    {
        auto& slot = v.slot(s);
        slot.setWaveform(dsp::Waveform::sine);
        slot.setVoices(s == 0 ? 1 : 0);
        slot.setRetrigger(true);
    }
    for (std::size_t p = 0; p < Voice::partCount; ++p)
    {
        auto& e = v.envelope(p);
        e.setAttack(0.0f);
        e.setDecay(0.0f);
        e.setSustain(1.0f);
        e.setRelease(0.005f);
        v.setFilterBypassed(p, true);
    }
}

/// Records each step the arpeggiator plays.
class StepLog final : public StepObserver
{
public:
    void stepPlayed(const StepRecord& record) override
    {
        steps.push_back(record);
    }
    std::vector<StepRecord> steps;
};

struct RenderResult
{
    Buffer out{2, 1};
    std::vector<StepRecord> steps;
    std::size_t allocations = 0;
    std::size_t overflow = 0;
};

/// The script through the arpeggiator and the allocator (Polyphony 16) over
/// `length` samples in host blocks of `hostBlock`. Allocations are counted
/// over the processing only; `logged` records the steps (which allocates).
inline RenderResult render(const Settings& s, const std::vector<ScriptKey>& script, std::size_t length,
                           std::size_t hostBlock, Timing timing = defaultTiming, std::uint64_t seed = 7,
                           bool logged = false)
{
    RenderResult r;
    r.out = Buffer{2, length};
    const auto block = r.out.block();
    Arp arp{s, timing, seed};
    auto voices = std::make_unique<Allocator>(seed, d6::minBlepTable64());
    voices->forEachVoice([](Voice& v) { sinePatch(v); });
    voices->prepare({.sampleRate = rate, .maxBlockSize = hostBlock, .numChannels = 2});
    arp.reset();
    StepLog log;
    log.steps.reserve(4096);
    if (logged)
    {
        arp.setObserver(&log);
    }
    std::vector<KeyEvent> keys;
    keys.reserve(script.size());
    auto events = std::make_unique<VoiceEvents>();
    std::size_t next = 0;
    {
        const AllocationCounter counter;
        for (std::size_t start = 0; start < length; start += hostBlock)
        {
            const auto n = std::min(hostBlock, length - start);
            keys.clear();
            while (next < script.size() && script[next].at < start + n)
            {
                const auto& k = script[next];
                keys.push_back({
                    .offset = static_cast<std::size_t>(k.at - start),
                    .on = k.on,
                    .key = k.key,
                    .velocity = k.velocity,
                });
                ++next;
            }
            arp.process(n, keys, *events);
            r.overflow += events->overflow;
            voices->process(block.subBlock(start, n), events->view(), {});
        }
        r.allocations = logged ? 0 : counter.count();
    }
    r.steps = log.steps;
    return r;
}

/// The steps the script plays, without audio.
inline std::vector<StepRecord> stepsOf(const Settings& s, const std::vector<ScriptKey>& script, std::size_t length,
                                       Timing timing = defaultTiming, std::uint64_t seed = 7)
{
    Arp arp{s, timing, seed};
    arp.reset();
    StepLog log;
    arp.setObserver(&log);
    auto events = std::make_unique<VoiceEvents>();
    std::vector<KeyEvent> keys;
    std::size_t next = 0;
    constexpr std::size_t hostBlock = 512;
    for (std::size_t start = 0; start < length; start += hostBlock)
    {
        const auto n = std::min(hostBlock, length - start);
        keys.clear();
        while (next < script.size() && script[next].at < start + n)
        {
            const auto& k = script[next];
            keys.push_back({
                .offset = static_cast<std::size_t>(k.at - start),
                .on = k.on,
                .key = k.key,
                .velocity = k.velocity,
            });
            ++next;
        }
        arp.process(n, keys, *events);
    }
    return log.steps;
}

/// The first note of each step, or -1.
inline std::vector<int> firstKeys(const std::vector<StepRecord>& steps)
{
    std::vector<int> out;
    out.reserve(steps.size());
    for (const auto& st : steps)
    {
        out.push_back(st.notes.count == 0 ? -1 : st.notes.notes[0].key);
    }
    return out;
}

/// The largest sample difference over both channels, in dBFS (-inf when
/// the same to the bit), and the first sample that differs.
struct Difference
{
    double peakDb = -std::numeric_limits<double>::infinity();
    std::size_t first = 0;
    bool identical = true;
};

inline Difference difference(const Buffer& a, const Buffer& b)
{
    Difference d;
    float peak = 0.0f;
    for (std::size_t c = 0; c < 2; ++c)
    {
        const auto x = a.channel(c);
        const auto y = b.channel(c);
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const float e = std::abs(x[i] - y[i]);
            if (e > 0.0f)
            {
                if (d.identical || i < d.first)
                {
                    d.first = i;
                }
                d.identical = false;
                peak = std::max(peak, e);
            }
        }
    }
    if (!d.identical)
    {
        d.peakDb = 20.0 * std::log10(static_cast<double>(peak));
    }
    return d;
}

} // namespace anoesis::test::arp_pattern
