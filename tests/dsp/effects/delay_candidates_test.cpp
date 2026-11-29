// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the delay's stage-1 candidates (M1.7 task 6; docs/dsp/delay.md):
// each law as defined, Dry/Wet 0 the input to the bit, the echoes at their
// times, Smear 0 exact under both smears, feedback's decay per pass,
// ping-pong's echo pattern under both routings, the time changes, stability
// at the extremes and every rate, silence, mono, the switch, the
// coefficients' grid, the output against the host's block size, allocation
// and the lifecycle contract. The measurements that compare the candidates
// are in delay_report.cpp.

#include "delay_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace dl = anoesis::test::delay;
using anoesis::dsp::NoteValue;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

/// The default settings, named (clang-tidy misreads f({}, {...})).
const dl::Settings defaults;

Buffer stereoSine(double hz, double amplitude, std::size_t n)
{
    Buffer b{2, n};
    const auto left = anoesis::test::sine(hz, rate, n, amplitude);
    const auto right = anoesis::test::sine(hz * 1.01, rate, n, amplitude * 0.9);
    std::ranges::copy(left, b.channel(0).begin());
    std::ranges::copy(right, b.channel(1).begin());
    return b;
}

Buffer stereoNoise(std::size_t n, float amplitude, std::uint64_t seed)
{
    Buffer b{2, n};
    anoesis::dsp::Random random{seed};
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (auto& v : b.channel(c))
        {
            v = amplitude * random.nextBipolar();
        }
    }
    return b;
}

Buffer monoBuffer(std::span<const float> x)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    return b;
}

struct Knobs
{
    float leftSeconds = 0.05f;
    float rightSeconds = 0.075f;
    float feedback = 0.4f;
    bool pingPong = false;
    float spread = 1.0f;
    float width = 1.0f;
    float lowCut = 0.0f;
    float highCut = 0.0f;
    float smear = 0.0f;
    float dryWet = 0.3f;
};

dl::Delay prepared(const dl::Settings& settings, const Knobs& k, float sampleRate = rate, std::size_t maxBlock = 4096)
{
    dl::Delay p{settings};
    p.setTimesImmediately(k.leftSeconds, k.rightSeconds);
    p.setFeedbackImmediately(k.feedback);
    p.setPingPongImmediately(k.pingPong);
    p.setSpreadImmediately(k.spread);
    p.setWidthImmediately(k.width);
    p.setLowCutImmediately(k.lowCut);
    p.setHighCutImmediately(k.highCut);
    p.setSmearImmediately(k.smear);
    p.setDryWetImmediately(k.dryWet);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

void moveEveryKnob(dl::Delay& p)
{
    p.setTimes(0.031f, 0.09f);
    p.setFeedback(0.8f);
    p.setPingPong(true);
    p.setSpread(0.3f);
    p.setWidth(0.2f);
    p.setLowCut(0.4f);
    p.setHighCut(0.5f);
    p.setSmear(0.7f);
    p.setDryWet(0.8f);
}

/// Renders `input` through `p` in host blocks of `block` samples, the switch
/// toggled at `toggleAt` (if non-zero) and every knob moved at `moveAt`.
Buffer render(dl::Delay& p, const Buffer& input, std::size_t block, std::size_t toggleAt = 0, std::size_t moveAt = 0)
{
    Buffer out = input;
    auto const all = out.block();
    std::size_t at = 0;
    const auto n = out.numSamples();
    while (at < n)
    {
        auto end = std::min(n, at + block);
        for (const auto event : {toggleAt, moveAt})
        {
            if (event > at && event < end)
            {
                end = event;
            }
        }
        if (toggleAt != 0 && at == toggleAt)
        {
            p.setEnabled(!p.enabled());
        }
        if (moveAt != 0 && at == moveAt)
        {
            moveEveryKnob(p);
        }
        p.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

/// The wet's impulse response (Dry/Wet 100%) to a click on the left, the
/// right, or both.
Buffer impulseResponse(const dl::Settings& settings, Knobs k, std::size_t n, float left = 1.0f, float right = 1.0f,
                       float sampleRate = rate)
{
    k.dryWet = 1.0f;
    auto p = prepared(settings, k, sampleRate);
    Buffer b{2, n};
    b.channel(0)[0] = left;
    b.channel(1)[0] = right;
    anoesis::dsp::processInChunks(p, b.block(), 4096);
    return b;
}

/// The energy of channel `c` in [at - 8, at + length).
double energyNear(const Buffer& b, std::size_t c, std::size_t at, std::size_t length = 8)
{
    double e = 0.0;
    for (std::size_t i = at - 8; i < at + length; ++i)
    {
        const double v = b.channel(c)[i];
        e += v * v;
    }
    return e;
}

/// A spread of settings: every value of every candidate axis appears at least
/// once.
std::vector<dl::Settings> settingsSpread()
{
    std::vector<dl::Settings> all;
    all.push_back({});
    all.push_back({
        .pingPongInput = dl::PingPongInput::panOutput,
        .timeRead = dl::TimeRead::fractional,
        .timeChange = dl::TimeChange::ramp,
    });
    all.push_back(
        {.timeChange = dl::TimeChange::step, .place = dl::Place::onWet, .filterSlope = dl::FilterSlope::twoPole});
    all.push_back({.timeFadeSeconds = 0.01f, .filterSlope = dl::FilterSlope::onePole});
    all.push_back({
        .timeRead = dl::TimeRead::fractional,
        .smearKind = dl::SmearKind::dispersion,
        .mixLaw = dl::MixLaw::linear,
    });
    all.push_back({
        .place = dl::Place::onWet,
        .smearKind = dl::SmearKind::dispersion,
        .coefficientUpdate = dl::CoefficientUpdate::grid,
        .switching = dl::Switching::skip,
    });
    all.push_back({.fadeWrites = false, .rampSeconds = 0.0f, .smearRampSeconds = 0.0f, .flushBelow = 0.0f});
    all.push_back({.maxFeedback = 1.0f, .flushBelow = 0x1p-126f, .maxDelaySeconds = 2.0f});
    return all;
}

} // namespace

TEST_CASE("Delay candidates: the laws", "[delay]")
{
    SECTION("Low Cut: 3.23 Hz to 26.5 kHz, 13 octaves (the template's converter)")
    {
        CHECK_THAT(dl::lowCutHzFor(0.0f), WithinULP(3.2328f, 0));
        CHECK_THAT(dl::lowCutHzFor(1.0f), WithinRel(26483.1f, 1e-5f));
        CHECK_THAT(dl::lowCutHzFor(0.5f), WithinRel(3.2328f * std::exp2(6.5f), 1e-6f));
        // The converter's own fit, 3.2328 e^(9.0109 v), within its rounding.
        CHECK_THAT(dl::lowCutHzFor(0.7f), WithinRel(3.2328f * std::exp(9.0109f * 0.7f), 1e-4f));
    }
    SECTION("High Cut: 21.12 kHz down to 82.5 Hz, 8 octaves")
    {
        CHECK_THAT(dl::highCutHzFor(0.0f), WithinULP(21120.0f, 0));
        CHECK_THAT(dl::highCutHzFor(1.0f), WithinRel(82.5f, 1e-6f));
        CHECK_THAT(dl::highCutHzFor(0.3f), WithinRel(21120.0f * std::exp(-5.545f * 0.3f), 1e-4f));
    }
    SECTION("The prewarp stops at 0.49 fs")
    {
        CHECK_THAT(dl::prewarp(30000.0f, 44100.0f), WithinULP(dl::prewarp(0.49f * 44100.0f, 44100.0f), 0));
        CHECK_THAT(dl::prewarp(1000.0f, rate), WithinRel(std::tan(std::numbers::pi_v<float> * 1000.0f / rate), 1e-6f));
    }
    SECTION("The matched lowpass: the analog one-pole's magnitude at DC, the cutoff and Nyquist, at every rate")
    {
        for (const float r : {44100.0f, 48000.0f, 96000.0f})
        {
            for (const float hz : {3.2328f, 330.0f, 5280.0f, 21120.0f, 26483.0f})
            {
                const auto c = dl::matchedLowpass(hz, r);
                const auto mag = [&](double w)
                {
                    const std::complex<double> z = std::polar(1.0, -w);
                    const double a1 = static_cast<double>(c.b0) + static_cast<double>(c.b1) - 1.0;
                    return std::abs((static_cast<double>(c.b0) + (static_cast<double>(c.b1) * z)) / (1.0 + (a1 * z)));
                };
                const auto analog = [&](double f)
                {
                    return 1.0 / std::sqrt(1.0 + ((f / hz) * (f / hz)));
                };
                INFO("rate " << r << " cutoff " << hz);
                CHECK_THAT(mag(0.0), WithinAbs(1.0, 1e-12));
                CHECK_THAT(mag(std::numbers::pi), WithinRel(analog(0.5 * r), 1e-3));
                const double fm = std::min(static_cast<double>(hz), 0.25 * r);
                CHECK_THAT(mag(2.0 * std::numbers::pi * fm / r), WithinRel(analog(fm), 1e-3));
            }
        }
    }
    SECTION("A dispersion stage: a unit delay at tau 1; its group delay at DC is tau")
    {
        CHECK_THAT(dl::dispersionCoefficient(1.0f), WithinULP(0.0f, 0));
        for (const float tau : {2.0f, 10.0f, 48.0f})
        {
            const double a = dl::dispersionCoefficient(tau);
            // A first-order allpass (a + z^-1) / (1 + a z^-1): (1 - a) / (1 + a) at DC.
            CHECK_THAT((1.0 - a) / (1.0 + a), WithinRel(static_cast<double>(tau), 1e-5));
        }
    }
    SECTION("Spread's input: L and R apart at 0, summed into A at 10, a centred input's power kept")
    {
        const auto zero = dl::spreadInputFor(0.3f, -0.7f, 0.0f);
        CHECK_THAT(zero.a, WithinULP(0.3f, 0));
        CHECK_THAT(zero.b, WithinULP(-0.7f, 0));
        const auto ten = dl::spreadInputFor(0.3f, -0.7f, 1.0f);
        CHECK_THAT(ten.a, WithinRel(-0.4f / std::numbers::sqrt2_v<float>, 1e-6f));
        CHECK_THAT(ten.b, WithinULP(0.0f, 0));
        for (const float s : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        {
            const auto c = dl::spreadInputFor(1.0f, 1.0f, s);
            CHECK_THAT((c.a * c.a) + (c.b * c.b), WithinRel(2.0f, 1e-6f));
        }
    }
}

TEST_CASE("Delay candidates: Dry/Wet 0 is the input to the bit", "[delay]")
{
    const auto input = stereoNoise(6000, 0.5f, 3);
    for (const auto& settings : settingsSpread())
    {
        auto p = prepared(settings, {.feedback = 1.0f, .pingPong = true, .smear = 0.6f, .dryWet = 0.0f});
        CHECK(bitIdentical(render(p, input, 512), input));
    }
}

TEST_CASE("Delay candidates: each echo arrives at its time, synced or not, at every rate", "[delay]")
{
    // Feedback 0, so one echo; the cuts at their open ends spread it over a
    // few samples, so its peak is where the time puts it.
    struct Time
    {
        NoteValue value;
        double bpm = 120.0;
    };
    for (const float r : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto& [value, bpm] : {
                 Time{.value = NoteValue::dotted(1, 8), .bpm = 120.0},
                 Time{.value = NoteValue::triplet(1, 16), .bpm = 128.0},
                 Time{.value = NoteValue::straight(1, 2), .bpm = 93.0},
             })
        {
            for (const auto kind : {dl::SmearKind::diffusion, dl::SmearKind::dispersion})
            {
                const auto seconds = static_cast<float>(anoesis::dsp::noteSeconds(value, bpm));
                const auto expected = static_cast<std::size_t>(std::lround(seconds * r));
                INFO("rate " << r << " seconds " << seconds << " smear " << static_cast<int>(kind));
                const auto ir = impulseResponse({.smearKind = kind},
                                                {.leftSeconds = seconds, .rightSeconds = seconds, .feedback = 0.0f},
                                                expected + 64, 1.0f, 1.0f, r);
                // Nothing before the time, and the echo starts there (at 96
                // kHz the 21 kHz High Cut puts the peak a sample later).
                const auto left = ir.channel(0);
                for (std::size_t i = 0; i < expected; ++i)
                {
                    REQUIRE_THAT(left[i], WithinULP(0.0f, 0));
                }
                CHECK(std::fabs(left[expected]) > 0.3f);
            }
        }
    }
}

TEST_CASE("Delay candidates: at Smear 0 both smears are the same delay, to the bit", "[delay]")
{
    // Diffusers at g = 0 and dispersion stages at a = 0 are pure delays, and
    // the lines are read that much earlier.
    const auto input = stereoNoise(12000, 0.5f, 5);
    for (const auto place : {dl::Place::inLoop, dl::Place::onWet})
    {
        const Knobs k{
            .feedback = 0.7f,
            .pingPong = true,
            .spread = 0.4f,
            .lowCut = 0.3f,
            .highCut = 0.4f,
            .dryWet = 0.6f,
        };
        auto diffused = prepared({.place = place, .smearKind = dl::SmearKind::diffusion}, k);
        auto dispersed = prepared({.place = place, .smearKind = dl::SmearKind::dispersion}, k);
        CHECK(bitIdentical(render(diffused, input, 512), render(dispersed, input, 512)));
    }
}

TEST_CASE("Delay candidates: each pass through the loop scales the echo by k", "[delay]")
{
    // Feedback 100% under the 0.9 top: echo n+1's energy is 0.81 of echo n's.
    // A 20 ms burst at 1 kHz, where both open cuts (3 Hz and 21 kHz) are
    // within 0.01 dB of unity, so within 0.5%.
    const auto burst = anoesis::test::sine(1000.0, rate, 960, 0.5);
    Buffer x{2, 48000};
    std::ranges::copy(burst, x.channel(0).begin());
    std::ranges::copy(burst, x.channel(1).begin());
    auto p = prepared(defaults, {.leftSeconds = 0.1f, .rightSeconds = 0.1f, .feedback = 1.0f, .dryWet = 1.0f});
    const auto out = render(p, x, 4096);
    for (std::size_t echo = 1; echo < 9; ++echo)
    {
        const double now = energyNear(out, 0, echo * 4800, 1024);
        const double next = energyNear(out, 0, (echo + 1) * 4800, 1024);
        CHECK_THAT(next / now, WithinRel(0.81, 0.005));
    }
    SECTION("On the wet the loop is a pure gain: each echo k times the last")
    {
        const auto wet = impulseResponse({.place = dl::Place::onWet, .smearKind = dl::SmearKind::diffusion},
                                         {.leftSeconds = 0.1f, .rightSeconds = 0.1f, .feedback = 0.5f}, 24000);
        // Echoes 1 and 2 are the same filtered click, the second 0.45 times
        // the first, plus the 3 Hz Low Cut's tail from the first (6e-5).
        for (std::size_t i = 0; i < 64; ++i)
        {
            REQUIRE_THAT(wet.channel(0)[9600 + i], WithinAbs(0.45f * wet.channel(0)[4800 + i], 1e-4));
        }
    }
}

TEST_CASE("Delay candidates: ping-pong's echo pattern", "[delay]")
{
    // Delay L 100 ms, Delay R 150 ms, a centred click.
    const Knobs base{.leftSeconds = 0.1f, .rightSeconds = 0.15f, .feedback = 1.0f, .pingPong = true};
    const auto at = [](double seconds)
    {
        return static_cast<std::size_t>(std::lround(seconds * rate));
    };
    // Below 1e-6: nothing but the 3 Hz Low Cut's tail of an earlier echo.
    SECTION("Spread's input at 0: left (L), right (R), then both (L + R): Left-Center-Right")
    {
        Knobs k = base;
        k.spread = 0.0f;
        const auto ir = impulseResponse(defaults, k, at(0.5));
        CHECK(energyNear(ir, 0, at(0.1)) > 0.5);
        CHECK(energyNear(ir, 1, at(0.1)) < 1e-6);
        CHECK(energyNear(ir, 1, at(0.15)) > 0.5);
        CHECK(energyNear(ir, 0, at(0.15)) < 1e-6);
        // Within 0.1%: each side also holds the Low Cut's tail of its first
        // echo, 150 or 100 ms old.
        CHECK_THAT(energyNear(ir, 0, at(0.25)), WithinRel(energyNear(ir, 1, at(0.25)), 1e-3));
        CHECK(energyNear(ir, 0, at(0.25)) > 0.3);
    }
    SECTION("At 10 a pure ping-pong: left at L, right at L + R, left at 2L + R")
    {
        const auto ir = impulseResponse(defaults, base, at(0.5));
        CHECK(energyNear(ir, 0, at(0.1)) > 0.5);
        CHECK(energyNear(ir, 1, at(0.1)) < 1e-6);
        CHECK(energyNear(ir, 1, at(0.15)) < 1e-6);
        CHECK(energyNear(ir, 1, at(0.25)) > 0.3);
        CHECK(energyNear(ir, 0, at(0.25)) < 1e-6);
        CHECK(energyNear(ir, 0, at(0.35)) > 0.2);
    }
    SECTION("At Spread 10 both routings are the same, to the bit")
    {
        const auto a = impulseResponse(defaults, base, at(0.5), 0.7f, -0.2f);
        const auto b = impulseResponse({.pingPongInput = dl::PingPongInput::panOutput}, base, at(0.5), 0.7f, -0.2f);
        CHECK(bitIdentical(a, b));
    }
    SECTION("Output panning at 0: every echo centred, at the pure ping-pong's times")
    {
        Knobs k = base;
        k.spread = 0.0f;
        const auto ir = impulseResponse({.pingPongInput = dl::PingPongInput::panOutput}, k, at(0.5));
        CHECK(energyNear(ir, 0, at(0.15)) < 1e-6);
        for (const double t : {0.1, 0.25, 0.35})
        {
            CHECK_THAT(energyNear(ir, 0, at(t)), WithinRel(energyNear(ir, 1, at(t)), 1e-4));
        }
    }
    SECTION("Normal mode: each channel its own line and its own echoes")
    {
        Knobs k = base;
        k.pingPong = false;
        const auto ir = impulseResponse(defaults, k, at(0.5), 1.0f, 0.0f);
        CHECK(energyNear(ir, 0, at(0.1)) > 0.5);
        CHECK(energyNear(ir, 0, at(0.2)) > 0.3);
        for (std::size_t i = 0; i < ir.numSamples(); ++i)
        {
            REQUIRE_THAT(ir.channel(1)[i], WithinULP(0.0f, 0));
        }
    }
}

TEST_CASE("Delay candidates: a time change", "[delay]")
{
    // A 1050 Hz tone into Delay 50 ms, Feedback 0: change to 80 ms at 9600.
    // 30 ms is 31.5 periods, so the old and the new taps are in anti-phase.
    const auto input = stereoSine(1050.0, 0.5, 19200);
    const Knobs k{.leftSeconds = 0.05f, .rightSeconds = 0.05f, .feedback = 0.0f, .dryWet = 1.0f};
    const auto change = [&](const dl::Settings& s)
    {
        auto p = prepared(s, k);
        Buffer out = input;
        p.process(out.block().subBlock(0, 9600));
        p.setTimes(0.08f, 0.08f);
        p.process(out.block().subBlock(9600, 9600));
        return std::pair{std::move(out), std::move(p)};
    };
    // The smear's diffusers follow the line, so the change is heard their
    // length (118 samples here) after the read moves; the echo's time is
    // exact. The 3 Hz Low Cut's state remembers the jump for a while: within
    // 5e-3 (1% of the tone) after 64 samples.
    SECTION("Crossfade and step: past the change, the wet is the tone 80 ms late, as a fresh delay's")
    {
        for (const auto how : {dl::TimeChange::crossfade, dl::TimeChange::step})
        {
            const dl::Settings s{.timeChange = how};
            auto [out, p] = change(s);
            CHECK(p.readAt(0) + p.compensationSamples(0) > 3839.0f);
            CHECK(p.readAt(0) + p.compensationSamples(0) < 3841.0f);
            Knobs later = k;
            later.leftSeconds = 0.08f;
            later.rightSeconds = 0.08f;
            auto fresh = prepared(s, later);
            const auto expected = render(fresh, input, 512);
            const auto heard = static_cast<std::size_t>(p.compensationSamples(0));
            const auto fade = static_cast<std::size_t>(std::lround(s.timeFadeSeconds * rate));
            const std::size_t settled = 9600 + heard + (how == dl::TimeChange::crossfade ? fade : 0) + 64;
            for (std::size_t i = settled; i < 19200; ++i)
            {
                REQUIRE_THAT(out.channel(0)[i], WithinAbs(expected.channel(0)[i], 5e-3));
            }
        }
    }
    SECTION("Step: the change is at its sample; crossfade: the old and the new mixed over the fade")
    {
        auto [stepped, a] = change({.timeChange = dl::TimeChange::step});
        auto [faded, b] = change({.timeChange = dl::TimeChange::crossfade});
        const auto heard = static_cast<std::size_t>(a.compensationSamples(0));
        static_cast<void>(b);
        // Before the change is heard, the same; 100 samples into the fade,
        // apart; after it, the same again.
        CHECK_THAT(stepped.channel(0)[9600 + heard - 1], WithinULP(faded.channel(0)[9600 + heard - 1], 0));
        CHECK(std::fabs(stepped.channel(0)[9600 + heard + 100] - faded.channel(0)[9600 + heard + 100]) > 0.1f);
        const auto fade = static_cast<std::size_t>(std::lround(dl::Settings{}.timeFadeSeconds * rate));
        CHECK_THAT(stepped.channel(0)[9600 + heard + fade + 64],
                   WithinAbs(faded.channel(0)[9600 + heard + fade + 64], 5e-3));
    }
}

TEST_CASE("Delay candidates: stable at the extremes, at every rate", "[delay]")
{
    for (const float r : {44100.0f, 96000.0f, 192000.0f})
    {
        for (const auto kind : {dl::SmearKind::diffusion, dl::SmearKind::dispersion})
        {
            for (const float top : {0.9f, 1.0f})
            {
                for (const bool pingPong : {false, true})
                {
                    INFO("rate " << r << " smear " << static_cast<int>(kind) << " top " << top << " pp " << pingPong);
                    auto p = prepared({.filterSlope = dl::FilterSlope::twoPole, .smearKind = kind, .maxFeedback = top},
                                      {
                                          .leftSeconds = 0.003f,
                                          .rightSeconds = 0.0047f,
                                          .feedback = 1.0f,
                                          .pingPong = pingPong,
                                          .smear = 1.0f,
                                          .dryWet = 1.0f,
                                      },
                                      r);
                    // 50 ms of full-scale noise, then 450 ms of the loop alone.
                    const auto n = static_cast<std::size_t>(0.5f * r);
                    auto x = stereoNoise(n, 1.0f, 17);
                    for (std::size_t c = 0; c < 2; ++c)
                    {
                        std::fill(x.channel(c).begin() + static_cast<std::ptrdiff_t>(0.05f * r), x.channel(c).end(),
                                  0.0f);
                    }
                    const auto out = render(p, x, 4096);
                    float peak = 0.0f;
                    for (std::size_t c = 0; c < 2; ++c)
                    {
                        for (const float v : out.channel(c))
                        {
                            REQUIRE(std::isfinite(v));
                            peak = std::max(peak, std::fabs(v));
                        }
                    }
                    CHECK(peak < 20.0f);
                }
            }
        }
    }
}

TEST_CASE("Delay candidates: silence and mono", "[delay]")
{
    SECTION("Silence in gives exact silence out, and the delay is at rest")
    {
        for (const auto& settings : settingsSpread())
        {
            auto p = prepared(settings, {.feedback = 1.0f, .smear = 1.0f, .dryWet = 0.5f});
            const Buffer zero{2, 4096};
            CHECK(bitIdentical(render(p, zero, 512), zero));
            CHECK(p.isAtRest());
        }
    }
    SECTION("After a signal, at rest within the line's length and the tail's flush (Feedback 50%)")
    {
        // k = 0.45 a pass of 100 ms: -6.9 dB, so 2^-30 (-181 dB) in 2.6 s;
        // then the 4 s line must have emptied: under 8 s.
        for (const auto kind : {dl::SmearKind::diffusion, dl::SmearKind::dispersion})
        {
            auto p = prepared({.smearKind = kind},
                              {.leftSeconds = 0.1f, .rightSeconds = 0.1f, .feedback = 0.5f, .smear = 0.5f});
            Buffer x{2, std::size_t{8} * 48000};
            const auto tone = stereoSine(300.0, 0.9, 4800);
            for (std::size_t c = 0; c < 2; ++c)
            {
                std::ranges::copy(tone.channel(c), x.channel(c).begin());
            }
            static_cast<void>(render(p, x, 4096));
            CHECK(p.isAtRest());
        }
    }
    SECTION("A mono input stays mono at Width 0, in either mode")
    {
        const auto mono = monoBuffer(anoesis::test::sine(523.0, rate, 9000, 0.6));
        for (const auto& settings : settingsSpread())
        {
            for (const bool pingPong : {false, true})
            {
                auto narrow = prepared(settings, {.pingPong = pingPong, .width = 0.0f, .smear = 0.4f, .dryWet = 0.6f});
                const auto out = render(narrow, mono, 512);
                for (std::size_t i = 0; i < out.numSamples(); ++i)
                {
                    REQUIRE_THAT(out.channel(0)[i], WithinULP(out.channel(1)[i], 0));
                }
            }
            auto wide = prepared(settings, {.pingPong = true, .width = 1.0f, .dryWet = 0.6f});
            const auto spread = render(wide, mono, 512);
            CHECK(std::fabs(spread.channel(0)[8000] - spread.channel(1)[8000]) > 1e-5f);
        }
    }
}

TEST_CASE("Delay candidates: the switch", "[delay]")
{
    const auto input = stereoSine(220.0, 0.5, 8192);
    const Knobs k{.leftSeconds = 0.02f, .rightSeconds = 0.03f, .feedback = 0.6f, .dryWet = 0.5f};
    SECTION("Off, it is the input to the bit")
    {
        for (const auto switching : {dl::Switching::skip, dl::Switching::crossfade})
        {
            auto p = prepared({.switching = switching}, k);
            p.setEnabledImmediately(false);
            CHECK(bitIdentical(render(p, input, 512), input));
        }
    }
    SECTION("Skip: switching on renders as a fresh processor from that sample")
    {
        auto p = prepared({.switching = dl::Switching::skip}, k);
        p.setEnabledImmediately(false);
        const auto out = render(p, input, 512, 3000);
        auto fresh = prepared({.switching = dl::Switching::skip}, k);
        Buffer tail{2, 8192 - 3000};
        for (std::size_t c = 0; c < 2; ++c)
        {
            std::copy(input.channel(c).begin() + 3000, input.channel(c).end(), tail.channel(c).begin());
        }
        const auto expected = render(fresh, tail, 512);
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 3000; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(expected.channel(c)[i - 3000], 0));
            }
        }
    }
    SECTION("Crossfade: switched off, the input to the bit once the fade is done; on again, it starts empty")
    {
        auto p = prepared({.switching = dl::Switching::crossfade}, k);
        const auto out = render(p, input, 512, 2000);
        const std::size_t fadeEnd = 2000 + static_cast<std::size_t>(0.01f * rate);
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK(std::fabs(out.channel(c)[2000] - input.channel(c)[2000]) > 1e-4f);
            for (std::size_t i = fadeEnd; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(input.channel(c)[i], 0));
            }
        }
        p.setEnabled(true);
        static_cast<void>(render(p, Buffer{2, 1}, 512));
        CHECK(p.isAtRest());
    }
}

TEST_CASE("Delay candidates: the coefficients' grid settles on the per-sample ones", "[delay]")
{
    const auto input = stereoNoise(4096, 0.3f, 4);
    const Knobs k{.lowCut = 0.1f, .highCut = 0.1f, .smear = 0.1f};
    auto grid = prepared({.coefficientUpdate = dl::CoefficientUpdate::grid}, k);
    auto each = prepared({.coefficientUpdate = dl::CoefficientUpdate::hostSample}, k);
    static_cast<void>(render(grid, input, 512));
    static_cast<void>(render(each, input, 512));
    for (auto* p : {&grid, &each})
    {
        p->setLowCut(0.6f);
        p->setHighCut(0.7f);
        p->setSmear(0.9f);
    }
    // The ramps (10 ms for the cuts, 100 ms for Smear), then the next grid
    // point.
    static_cast<void>(render(grid, input, 512));
    static_cast<void>(render(each, input, 512));
    const auto& a = grid.cutCoefficients();
    const auto& b = each.cutCoefficients();
    for (const auto& [x, y] : {std::pair{a.highMatched, b.highMatched}, std::pair{a.lowMatched, b.lowMatched}})
    {
        CHECK_THAT(x.b0, WithinULP(y.b0, 0));
        CHECK_THAT(x.b1, WithinULP(y.b1, 0));
    }
}

TEST_CASE("Delay candidates: the output doesn't depend on the host's blocks", "[delay]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const Knobs k{.feedback = 0.6f, .spread = 0.5f, .width = 0.8f, .smear = 0.3f, .dryWet = 0.6f};
        auto reference = prepared(settings, k);
        const auto expected = render(reference, input, 4096, 5000, 1234);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            auto p = prepared(settings, k);
            INFO("block " << block);
            CHECK(bitIdentical(render(p, input, block, 5000, 1234), expected));
        }
    }
}

TEST_CASE("Delay candidates: a ramp across the switch off and on doesn't depend on the blocks", "[delay]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const auto run = [&](std::size_t block)
        {
            auto p = prepared(settings, {});
            Buffer out = input;
            auto const all = out.block();
            std::size_t at = 0;
            for (const std::size_t stop : {std::size_t{1000}, std::size_t{1200}, std::size_t{3000}, std::size_t{9000}})
            {
                while (at < stop)
                {
                    const auto end = std::min(stop, at + block);
                    p.process(all.subBlock(at, end - at));
                    at = end;
                }
                if (stop == 1000)
                {
                    p.setEnabled(false);
                }
                else if (stop == 1200)
                {
                    moveEveryKnob(p);
                }
                else if (stop == 3000)
                {
                    p.setEnabled(true);
                }
            }
            return out;
        };
        const auto expected = run(4096);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            INFO("block " << block);
            CHECK(bitIdentical(run(block), expected));
        }
    }
}

TEST_CASE("Delay candidates: process doesn't allocate", "[delay]")
{
    for (const auto& settings : settingsSpread())
    {
        const Knobs knobs;
        auto p = prepared(settings, knobs, rate, 512);
        Buffer buffer = stereoSine(110.0, 0.9, 512);
        std::size_t count = 0;
        {
            const anoesis::test::AllocationCounter counter;
            p.process(buffer.block());
            moveEveryKnob(p);
            p.setTimes(4.0f, 2.0f);
            p.setEnabled(false);
            p.process(buffer.block());
            p.setEnabled(true);
            p.process(buffer.block());
            count = counter.count();
        }
        CHECK(count == 0);
    }
}

TEST_CASE("Delay candidates: the lifecycle contract", "[delay]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto& settings : settingsSpread())
    {
        const auto make = [&]
        {
            dl::Delay p{settings};
            p.setTimesImmediately(0.021f, 0.034f);
            p.setFeedbackImmediately(0.7f);
            p.setPingPongImmediately(true);
            p.setSpreadImmediately(0.4f);
            p.setWidthImmediately(0.8f);
            p.setLowCutImmediately(0.2f);
            p.setHighCutImmediately(0.3f);
            p.setSmearImmediately(0.5f);
            p.setDryWetImmediately(0.5f);
            return p;
        };
        CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
    }
}
