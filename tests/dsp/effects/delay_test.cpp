// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's delay (M1.7 task 6, stage 2;
// docs/dsp/delay.md#as-built): the laws and the synced values, the
// diffusion smear behind its interface, and dsp::effects::Delay bit for bit
// the stage-1 prototype in its decided settings (delay_candidates.hpp,
// Settings{}) at host blocks 1, 37 and 4096 at three rates, with the
// deliberate breaks each told apart; off, Dry/Wet 0, every echo at its time,
// the longest time, Smear 0, silence, at rest, the knobs' clamps, mono,
// allocation and the lifecycle contract.

#include "delay_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/delay.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace fx = anoesis::dsp::effects;
namespace proto = anoesis::test::delay;
using anoesis::dsp::NoteValue;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

/// A stereo test signal: a swelling mix of two tones and noise on the left,
/// a sine on the right.
Buffer probe(std::size_t n, float sampleRate = rate)
{
    Buffer b{2, n};
    const auto a = anoesis::test::sine(173.0, sampleRate, n, 0.5);
    const auto c = anoesis::test::sine(6100.0, sampleRate, n, 0.2);
    const auto right = anoesis::test::sine(517.0, sampleRate, n, 0.6);
    anoesis::dsp::Random random{17};
    for (std::size_t i = 0; i < n; ++i)
    {
        const float swell = 0.3f + (0.7f * static_cast<float>(i) / static_cast<float>(n));
        b.channel(0)[i] = ((a[i] + c[i]) * swell) + (0.05f * random.nextBipolar());
        b.channel(1)[i] = right[i] * (1.3f - swell);
    }
    return b;
}

/// `x` followed by `silence` samples of silence.
Buffer withTail(const Buffer& x, std::size_t silence)
{
    Buffer b{2, x.numSamples() + silence};
    for (std::size_t c = 0; c < 2; ++c)
    {
        std::ranges::copy(x.channel(c), b.channel(c).begin());
    }
    return b;
}

struct Knobs
{
    float leftSeconds = 0.0517f;
    float rightSeconds = 0.0731f;
    float feedback = 0.5f;
    bool pingPong = false;
    float spread = 1.0f;
    float width = 1.0f;
    float lowCut = 0.1f;
    float highCut = 0.2f;
    float smear = 0.3f;
    float dryWet = 0.4f;
};

/// A script of events at host samples, applied to either processor.
struct Event
{
    std::size_t at = 0;
    enum class What : std::uint8_t
    {
        times,
        feedback,
        pingPong,
        spread,
        width,
        lowCut,
        highCut,
        smear,
        dryWet,
        enabled,
    } what = What::times;
    float value = 0.0f;
    float right = 0.0f; ///< What::times: Delay R
};

/// Every knob moved; a time change during its own crossfade; times past
/// both ends; PingPong on and off with echoes in the lines; the switch off
/// with knobs moved during its fade (and a 3 ms time, so the faded input is
/// heard) and on again; out-of-range values; Feedback low at the end so the
/// tail reaches the flush threshold.
const std::vector<Event>& script()
{
    using enum Event::What;
    static const std::vector<Event> events{
        {.at = 300, .what = times, .value = 0.0389f, .right = 0.0611f},
        {.at = 700, .what = feedback, .value = 0.85f},
        {.at = 900, .what = pingPong, .value = 1.0f},
        {.at = 1100, .what = spread, .value = 0.3f},
        {.at = 1300, .what = times, .value = 0.0283f, .right = 0.0907f},
        {.at = 1500, .what = lowCut, .value = 0.4f},
        {.at = 1700, .what = highCut, .value = 0.6f},
        {.at = 1900, .what = smear, .value = 0.8f},
        {.at = 2100, .what = width, .value = 0.2f},
        {.at = 2300, .what = times, .value = 0.001f, .right = 0.0045f},
        {.at = 2700, .what = dryWet, .value = 0.9f},
        {.at = 5000, .what = enabled, .value = 0.0f},
        {.at = 5100, .what = smear, .value = 0.2f},
        {.at = 5150, .what = feedback, .value = 0.4f},
        {.at = 5200, .what = times, .value = 0.0047f, .right = 0.0033f},
        {.at = 5600, .what = enabled, .value = 1.0f},
        {.at = 6000, .what = times, .value = 7.0f, .right = 0.05f},
        {.at = 6300, .what = pingPong, .value = 0.0f},
        {.at = 6600, .what = lowCut, .value = -1.0f},
        {.at = 6900, .what = highCut, .value = 2.0f},
        {.at = 7200, .what = spread, .value = 1.5f},
        {.at = 7500, .what = times, .value = 0.0517f, .right = 0.0731f},
        {.at = 7800, .what = width, .value = 1.3f},
        {.at = 8100, .what = dryWet, .value = 0.35f},
        {.at = 8400, .what = smear, .value = 0.0f},
        {.at = 8700, .what = highCut, .value = 0.1f},
        {.at = 9000, .what = lowCut, .value = 0.05f},
        {.at = 9300, .what = feedback, .value = 0.3f},
    };
    return events;
}

template <typename P>
void apply(P& p, const Event& e)
{
    switch (e.what)
    {
    case Event::What::times:
        p.setTimes(e.value, e.right);
        break;
    case Event::What::feedback:
        p.setFeedback(e.value);
        break;
    case Event::What::pingPong:
        p.setPingPong(e.value > 0.5f);
        break;
    case Event::What::spread:
        p.setSpread(e.value);
        break;
    case Event::What::width:
        p.setWidth(e.value);
        break;
    case Event::What::lowCut:
        p.setLowCut(e.value);
        break;
    case Event::What::highCut:
        p.setHighCut(e.value);
        break;
    case Event::What::smear:
        p.setSmear(e.value);
        break;
    case Event::What::dryWet:
        p.setDryWet(e.value);
        break;
    case Event::What::enabled:
        p.setEnabled(e.value > 0.5f);
        break;
    }
}

/// Renders `input` through `p` in host blocks of `block` samples, the
/// script's events at their samples.
template <typename P>
Buffer render(P& p, const Buffer& input, std::size_t block, const std::vector<Event>& events)
{
    Buffer out = input;
    auto const all = out.block();
    std::size_t at = 0;
    std::size_t next = 0;
    const auto n = out.numSamples();
    while (at < n)
    {
        while (next < events.size() && events[next].at == at)
        {
            apply(p, events[next]);
            ++next;
        }
        auto end = std::min(n, at + block);
        if (next < events.size() && events[next].at < end)
        {
            end = events[next].at;
        }
        p.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

template <typename P>
void setKnobs(P& p, const Knobs& k)
{
    p.setTimesImmediately(k.leftSeconds, k.rightSeconds);
    p.setFeedbackImmediately(k.feedback);
    p.setPingPongImmediately(k.pingPong);
    p.setSpreadImmediately(k.spread);
    p.setWidthImmediately(k.width);
    p.setLowCutImmediately(k.lowCut);
    p.setHighCutImmediately(k.highCut);
    p.setSmearImmediately(k.smear);
    p.setDryWetImmediately(k.dryWet);
}

fx::Delay library(const Knobs& k, std::size_t maxBlock = 4096, float sampleRate = rate)
{
    fx::Delay p;
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

proto::Delay prototype(const proto::Settings& s, const Knobs& k, float sampleRate = rate)
{
    proto::Delay p{s};
    setKnobs(p, k);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = 4096, .numChannels = 2});
    return p;
}

/// The wet's response to a click on both channels (Dry/Wet 100%).
template <typename P>
Buffer clickResponse(P& p, std::size_t n)
{
    Buffer b{2, n};
    b.channel(0)[0] = 1.0f;
    b.channel(1)[0] = 1.0f;
    anoesis::dsp::processInChunks(p, b.block(), 4096);
    return b;
}

std::string noteName(const NoteValue& n)
{
    std::string s = std::to_string(n.base.numerator()) + "/" + std::to_string(n.base.denominator());
    if (n.kind == anoesis::dsp::NoteKind::triplet)
    {
        s += 'T';
    }
    else if (n.kind == anoesis::dsp::NoteKind::dotted)
    {
        s += 'D';
    }
    return s;
}

} // namespace

TEST_CASE("Delay: the decided settings are the prototype's defaults", "[delay]")
{
    // The bit-for-bit tests compare against Settings{}: these pin it to the
    // decision (docs/dsp/delay.md#the-decision).
    const proto::Settings s;
    CHECK(s.pingPongInput == proto::PingPongInput::spreadInput);
    CHECK(s.timeRead == proto::TimeRead::wholeSamples);
    CHECK(s.timeChange == proto::TimeChange::crossfade);
    CHECK(s.place == proto::Place::inLoop);
    CHECK(s.filterSlope == proto::FilterSlope::matchedOnePole);
    CHECK(s.smearKind == proto::SmearKind::diffusion);
    CHECK(s.mixLaw == proto::MixLaw::equalPower);
    CHECK(s.coefficientUpdate == proto::CoefficientUpdate::hostSample);
    CHECK(s.switching == proto::Switching::crossfade);
    CHECK(s.fadeWrites);
    CHECK_THAT(s.timeFadeSeconds, WithinULP(fx::delayTimeFadeSeconds, 0));
    CHECK_THAT(s.maxFeedback, WithinULP(fx::delayMaxFeedback, 0));
    CHECK_THAT(s.maxDiffusion, WithinULP(fx::DelayDiffusion4::maxGain, 0));
    CHECK_THAT(s.rampSeconds, WithinULP(fx::delayRampSeconds, 0));
    CHECK_THAT(s.smearRampSeconds, WithinULP(fx::delaySmearRampSeconds, 0));
    CHECK_THAT(s.flushBelow, WithinULP(fx::delayFlushThreshold, 0));
    CHECK_THAT(s.maxDelaySeconds, WithinULP(fx::delayMaxSeconds, 0));
    CHECK_THAT(proto::minDelaySeconds, WithinULP(fx::delayMinSeconds, 0));
    CHECK_THAT(fx::delayFlushThreshold, WithinULP(0x1p-30f, 0));
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t k = 0; k < 4; ++k)
        {
            CHECK_THAT(fx::DelayDiffusion4::diffuserSeconds[c][k], WithinULP(proto::diffuserSeconds[c][k], 0));
        }
    }
}

TEST_CASE("Delay: the laws are the prototype's to the bit", "[delay]")
{
    for (int i = 0; i <= 100; ++i)
    {
        const float v = static_cast<float>(i) / 100.0f;
        REQUIRE_THAT(fx::delayLowCutHzFor(v), WithinULP(proto::lowCutHzFor(v), 0));
        REQUIRE_THAT(fx::delayHighCutHzFor(v), WithinULP(proto::highCutHzFor(v), 0));
        for (const float fs : {44100.0f, 48000.0f, 96000.0f})
        {
            for (const float hz : {proto::lowCutHzFor(v), proto::highCutHzFor(v)})
            {
                const auto a = fx::delayMatchedLowpass(hz, fs);
                const auto b = proto::matchedLowpass(hz, fs);
                REQUIRE_THAT(a.b0, WithinULP(b.b0, 0));
                REQUIRE_THAT(a.b1, WithinULP(b.b1, 0));
            }
        }
        const auto a = fx::delaySpreadInput(0.37f, -0.81f, v);
        const auto b = proto::spreadInputFor(0.37f, -0.81f, v);
        REQUIRE_THAT(a.a, WithinULP(b.a, 0));
        REQUIRE_THAT(a.b, WithinULP(b.b, 0));
    }
    SECTION("The matched lowpass settles on a constant input within float's stall, however near 1 its pole")
    {
        // Its coefficients' DC gain is 1 exactly (a1 = b0 + b1 - 1). Run in
        // float, it moves by (b0 + b1)(x - y) a sample and stops once that is
        // below half an ulp: within ulp / (b0 + b1) of the input, 1.1e-4 at
        // 3.23 Hz. There is no gain error beyond that stall.
        for (const float hz : {3.2328f, 82.5f, 21120.0f})
        {
            fx::DelayLowpass lp;
            const auto c = fx::delayMatchedLowpass(hz, rate);
            float y = 0.0f;
            for (int i = 0; i < 200000; ++i)
            {
                y = lp.step(0.75f, c, 0.0f);
            }
            const float ulp = std::nextafter(0.75f, 1.0f) - 0.75f;
            INFO("cutoff " << hz);
            CHECK(std::fabs(y - 0.75f) <= ulp / (c.b0 + c.b1));
        }
    }
}

TEST_CASE("Delay: the synced values are the template's 16, shortest first", "[delay]")
{
    // The converter's DELAYTIMING list, in its order (inventory DL1).
    const std::array<const char*, 16> expected{
        "1/64",  "1/32T", "1/64D", "1/32", "1/16T", "1/32D", "1/16", "1/8T",
        "1/16D", "1/8",   "1/4T",  "1/8D", "1/4",   "1/2T",  "1/4D", "1/2",
    };
    REQUIRE(fx::delaySyncNoteValues.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
        CHECK(noteName(fx::delaySyncNoteValues[i]) == expected[i]);
        if (i > 0)
        {
            CHECK(fx::delaySyncNoteValues[i].wholeNotes() > fx::delaySyncNoteValues[i - 1].wholeNotes());
        }
    }
}

TEST_CASE("Delay: the diffusion smear meets the smear interface", "[delay]")
{
    STATIC_REQUIRE(fx::DelaySmear<fx::DelayDiffusion4>);
    fx::DelayDiffusion4 smear;
    smear.prepare(rate, fx::delayFlushThreshold);
    // Its length, which the line is read early by: the four diffusers in
    // whole samples, 0.29-1.03 ms.
    CHECK_THAT(smear.lengthSamples(0), WithinULP(14.0f + 23.0f + 34.0f + 47.0f, 0));
    CHECK_THAT(smear.lengthSamples(1), WithinULP(15.0f + 21.0f + 38.0f + 49.0f, 0));
    CHECK(smear.isSilent());
    // At amount 0 a pure delay of its length.
    smear.setAmount(0.0f);
    std::vector<float> out(200);
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        out[i] = smear.process(0, i == 0 ? 1.0f : 0.0f);
    }
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        CHECK_THAT(out[i], WithinULP(i == 118 ? 1.0f : 0.0f, 0));
    }
}

TEST_CASE("Delay: bit for bit the prototype's decided settings at any host block", "[delay]")
{
    const auto input = withTail(probe(10000), 4000);
    const Knobs defaults;
    const Knobs top{
        .leftSeconds = 4.0f,
        .rightSeconds = 4.0f,
        .feedback = 1.0f,
        .pingPong = true,
        .spread = 1.0f,
        .width = 1.0f,
        .lowCut = 1.0f,
        .highCut = 1.0f,
        .smear = 1.0f,
        .dryWet = 1.0f,
    };
    const Knobs bottom{
        .leftSeconds = 0.003f,
        .rightSeconds = 0.003f,
        .feedback = 0.0f,
        .pingPong = false,
        .spread = 0.0f,
        .width = 0.0f,
        .lowCut = 0.0f,
        .highCut = 0.0f,
        .smear = 0.0f,
        .dryWet = 0.1f,
    };
    const proto::Settings decided;
    for (const float fs : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto& k : {defaults, top, bottom})
        {
            auto reference = prototype(decided, k, fs);
            const auto expected = render(reference, input, 4096, script());
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto p = library(k, 4096, fs);
                INFO(fs << " Hz, Feedback " << k.feedback << ", block " << block);
                CHECK(bitIdentical(render(p, input, block, script()), expected));
            }
        }
    }
}

TEST_CASE("Delay: the deliberate breaks are each told apart", "[delay]")
{
    // The bit-for-bit test above would catch each undecided setting: the
    // library differs from the prototype under every one. The input ends in
    // 2.5 s of silence at Feedback 30%, where the tail falls past 2^-30.
    const auto input = withTail(probe(10000), 120000);
    struct Break
    {
        const char* name = "";
        proto::Settings settings;
    };
    const std::vector<Break> breaks{
        {.name = "output panning", .settings = {.pingPongInput = proto::PingPongInput::panOutput}},
        {.name = "the fractional read", .settings = {.timeRead = proto::TimeRead::fractional}},
        {.name = "a glide", .settings = {.timeChange = proto::TimeChange::ramp}},
        {.name = "a step", .settings = {.timeChange = proto::TimeChange::step}},
        {.name = "a 10 ms crossfade", .settings = {.timeFadeSeconds = 0.01f}},
        {.name = "the cuts and smear on the wet", .settings = {.place = proto::Place::onWet}},
        {.name = "the cuts first-order TPT", .settings = {.filterSlope = proto::FilterSlope::onePole}},
        {.name = "the cuts second-order TPT", .settings = {.filterSlope = proto::FilterSlope::twoPole}},
        {.name = "dispersion", .settings = {.smearKind = proto::SmearKind::dispersion}},
        {.name = "a top of 1", .settings = {.maxFeedback = 1.0f}},
        {.name = "linear Dry/Wet", .settings = {.mixLaw = proto::MixLaw::linear}},
        {.name = "the coefficients on the grid", .settings = {.coefficientUpdate = proto::CoefficientUpdate::grid}},
        {.name = "Smear's ramp 10 ms", .settings = {.smearRampSeconds = 0.01f}},
        {.name = "a skip switch", .settings = {.switching = proto::Switching::skip}},
        {.name = "an unfaded input", .settings = {.fadeWrites = false}},
        {.name = "stepped knobs", .settings = {.rampSeconds = 0.0f}},
        {.name = "flushed at FLT_MIN", .settings = {.flushBelow = std::numeric_limits<float>::min()}},
        {.name = "never flushed", .settings = {.flushBelow = 0.0f}},
    };
    REQUIRE(breaks.size() == 18);
    const Knobs k;
    // A break told apart means something only if the decided settings are
    // not: on this input the library is the decided prototype, to the bit.
    // (Without this, a pass-through would tell every break apart.)
    const proto::Settings decided;
    {
        auto reference = prototype(decided, k);
        auto p = library(k);
        REQUIRE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
    for (const auto& b : breaks)
    {
        auto reference = prototype(b.settings, k);
        auto p = library(k);
        INFO(b.name);
        CHECK_FALSE(bitIdentical(render(p, input, 512, script()), render(reference, input, 512, script())));
    }
}

TEST_CASE("Delay: off is the input to the bit, and Dry/Wet 0 is too", "[delay]")
{
    const auto input = probe(6000);
    SECTION("Switched off")
    {
        auto p = library({});
        p.setEnabledImmediately(false);
        CHECK_FALSE(p.enabled());
        CHECK(p.isAtRest());
        CHECK(bitIdentical(render(p, input, 512, {}), input));
    }
    SECTION("Dry/Wet 0, at Feedback 100%, ping-pong and Smear 10")
    {
        auto p = library({.feedback = 1.0f, .pingPong = true, .smear = 1.0f, .dryWet = 0.0f});
        CHECK(bitIdentical(render(p, input, 512, {}), input));
    }
}

TEST_CASE("Delay: each echo at its time, the synced values at every rate", "[delay]")
{
    // Feedback 0, the cuts open: nothing before the time, the echo there.
    for (const float fs : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto& value : fx::delaySyncNoteValues)
        {
            for (const double bpm : {93.0, 128.0})
            {
                const auto seconds = static_cast<float>(anoesis::dsp::noteSeconds(value, bpm));
                const auto expected = static_cast<std::size_t>(std::lround(seconds * fs));
                auto p = library(
                    {
                        .leftSeconds = seconds,
                        .rightSeconds = seconds,
                        .feedback = 0.0f,
                        .lowCut = 0.0f,
                        .highCut = 0.0f,
                        .smear = 0.0f,
                        .dryWet = 1.0f,
                    },
                    4096, fs);
                const auto ir = clickResponse(p, expected + 8);
                INFO(fs << " Hz, " << noteName(value) << " at " << bpm << " BPM");
                const auto left = ir.channel(0);
                REQUIRE(std::ranges::all_of(left.first(expected), [](float v) { return v <= 0.0f && v >= 0.0f; }));
                CHECK(std::fabs(left[expected]) > 0.3f);
            }
        }
    }
}

TEST_CASE("Delay: the times clamp to 3 ms and 4 s", "[delay]")
{
    // 7 s is 4 s: the echo at exactly 192000 samples, nothing before.
    const Knobs k{
        .leftSeconds = 7.0f,
        .rightSeconds = 0.001f,
        .feedback = 0.0f,
        .lowCut = 0.0f,
        .highCut = 0.0f,
        .smear = 0.0f,
        .dryWet = 1.0f,
    };
    auto p = library(k);
    const auto ir = clickResponse(p, 192010);
    const auto left = ir.channel(0);
    REQUIRE(std::ranges::all_of(left.first(192000), [](float v) { return v <= 0.0f && v >= 0.0f; }));
    CHECK(std::fabs(left[192000]) > 0.3f);
    // 1 ms is 3 ms: 144 samples.
    const auto right = ir.channel(1);
    REQUIRE(std::ranges::all_of(right.first(144), [](float v) { return v <= 0.0f && v >= 0.0f; }));
    CHECK(std::fabs(right[144]) > 0.3f);
}

TEST_CASE("Delay: Smear 0 is the line's echo, to the bit", "[delay]")
{
    // The prototype's dispersion at Smear 0 is a pure delay too (its
    // candidates' test), so the library at Smear 0 is a delay with no smear.
    const auto input = probe(12000);
    const Knobs k{.feedback = 0.7f, .pingPong = true, .spread = 0.4f, .smear = 0.0f, .dryWet = 0.6f};
    auto p = library(k);
    auto plain = prototype({.smearKind = proto::SmearKind::dispersion}, k);
    CHECK(bitIdentical(render(p, input, 512, {}), render(plain, input, 512, {})));
}

TEST_CASE("Delay: silence gives silence, and the delay comes to rest", "[delay]")
{
    SECTION("Silence from the start")
    {
        auto p = library({.feedback = 1.0f, .smear = 1.0f}, 512);
        const Buffer silence{2, 4096};
        CHECK(bitIdentical(render(p, silence, 512, {}), silence));
        CHECK(p.isAtRest());
    }
    SECTION("After a tone, at rest within 7 s at Feedback 50% (the tail, then the 4 s line), the output exactly 0")
    {
        auto p = library({.leftSeconds = 0.1f, .rightSeconds = 0.1f, .feedback = 0.5f, .dryWet = 0.5f}, 512);
        static_cast<void>(render(p, probe(4800), 512, {}));
        CHECK_FALSE(p.isAtRest());
        const Buffer silence{2, std::size_t{7} * 48000};
        const auto out = render(p, silence, 512, {});
        CHECK(p.isAtRest());
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK_THAT(out.channel(c)[out.numSamples() - 1], WithinULP(0.0f, 0));
        }
    }
}

TEST_CASE("Delay: the knobs clamp to their ranges, and there is no latency", "[delay]")
{
    const auto input = probe(4096);
    const Knobs over{
        .leftSeconds = 0.02f,
        .rightSeconds = 0.03f,
        .feedback = 3.0f,
        .pingPong = true,
        .spread = 9.0f,
        .width = 5.0f,
        .lowCut = 4.0f,
        .highCut = 2.0f,
        .smear = 7.0f,
        .dryWet = 2.0f,
    };
    Knobs top = over;
    top.feedback = 1.0f;
    top.spread = 1.0f;
    top.width = 1.0f;
    top.lowCut = 1.0f;
    top.highCut = 1.0f;
    top.smear = 1.0f;
    top.dryWet = 1.0f;
    auto a = library(over);
    auto b = library(top);
    CHECK(bitIdentical(render(a, input, 512, {}), render(b, input, 512, {})));
    auto c = library(top);
    CHECK_FALSE(bitIdentical(render(c, input, 512, {}), input));
    Knobs under = over;
    under.feedback = -1.0f;
    under.spread = -2.0f;
    under.width = -1.0f;
    under.lowCut = -3.0f;
    under.highCut = -1.0f;
    under.smear = -1.0f;
    under.dryWet = -0.5f;
    Knobs bottom = under;
    bottom.feedback = 0.0f;
    bottom.spread = 0.0f;
    bottom.width = 0.0f;
    bottom.lowCut = 0.0f;
    bottom.highCut = 0.0f;
    bottom.smear = 0.0f;
    bottom.dryWet = 0.0f;
    auto d = library(under);
    auto e = library(bottom);
    CHECK(bitIdentical(render(d, input, 512, {}), render(e, input, 512, {})));
    CHECK_THAT(fx::Delay::latencySamples(), WithinULP(0.0f, 0));
}

TEST_CASE("Delay: a mono input stays mono at Width 0, in either mode", "[delay]")
{
    Buffer mono{2, 6000};
    const auto x = anoesis::test::sine(220.0, rate, 6000, 0.8);
    std::ranges::copy(x, mono.channel(0).begin());
    std::ranges::copy(x, mono.channel(1).begin());
    for (const bool pingPong : {false, true})
    {
        auto p = library({.pingPong = pingPong, .width = 0.0f, .dryWet = 0.7f});
        const auto out = render(p, mono, 512, {});
        INFO("ping-pong " << pingPong);
        CHECK(std::ranges::equal(out.channel(0), out.channel(1)));
        CHECK_FALSE(bitIdentical(out, mono)); // the wet is there
    }
}

TEST_CASE("Delay: process doesn't allocate", "[delay]")
{
    const Knobs defaults;
    auto p = library(defaults, 512);
    Buffer buffer = probe(512);
    std::size_t count = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.process(buffer.block());
        p.setTimes(4.0f, 0.2f);
        p.setFeedback(1.0f);
        p.setPingPong(true);
        p.setLowCut(0.7f);
        p.setSmear(1.0f);
        p.process(buffer.block());
        p.setEnabled(false);
        p.process(buffer.block());
        p.setEnabled(true);
        p.process(buffer.block());
        count = counter.count();
    }
    CHECK(count == 0);
}

TEST_CASE("Delay: the lifecycle contract", "[delay]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    const auto make = []
    {
        fx::Delay p;
        setKnobs(p, {
                        .leftSeconds = 0.021f,
                        .rightSeconds = 0.034f,
                        .feedback = 0.7f,
                        .pingPong = true,
                        .spread = 0.4f,
                        .width = 0.8f,
                        .lowCut = 0.2f,
                        .highCut = 0.3f,
                        .smear = 0.5f,
                        .dryWet = 0.5f,
                    });
        return p;
    };
    CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
}

TEST_CASE("Delay: a knob moved during the switch-off's fade doesn't make the output depend on the blocks", "[delay]")
{
    // The chorus's stage-2 finding, kept: the ramps (and a time change) stop
    // where the fade does.
    const auto input = probe(9000);
    const std::vector<Event> events{
        {.at = 1000, .what = Event::What::enabled, .value = 0.0f},
        {.at = 1200, .what = Event::What::smear, .value = 0.9f},
        {.at = 1300, .what = Event::What::times, .value = 0.031f, .right = 0.012f},
        {.at = 3000, .what = Event::What::enabled, .value = 1.0f},
    };
    const proto::Settings decided;
    const Knobs defaults;
    auto reference = prototype(decided, defaults);
    const auto expected = render(reference, input, 4096, events);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        auto p = library(defaults);
        INFO("block " << block);
        CHECK(bitIdentical(render(p, input, block, events), expected));
    }
}
