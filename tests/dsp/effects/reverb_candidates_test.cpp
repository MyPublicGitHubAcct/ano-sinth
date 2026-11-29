// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the reverb's stage-1 candidates (M1.7 task 5; docs/dsp/reverb.md):
// each law as defined, Dry/Wet 0 the input to the bit, the decay against its
// law in every topology, PreDelay as a whole-sample delay of the wet,
// stability at the extremes and every rate, silence, mono, the switch, the
// loops' grid, the output against the host's block size, allocation and the
// lifecycle contract. The measurements that compare the candidates are in
// reverb_report.cpp.

#include "reverb_candidates.hpp"

#include "../support/allocation_counter.hpp"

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

namespace rv = anoesis::test::reverb;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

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
    float size = 0.5f;
    float damp = 0.3f;
    float predelayMs = 0.0f;
    float width = 1.0f;
    float dryWet = 0.3f;
};

rv::Reverb prepared(const rv::Settings& settings, const Knobs& k, float sampleRate = rate, std::size_t maxBlock = 4096)
{
    rv::Reverb p{settings};
    p.setSizeImmediately(k.size);
    p.setDampImmediately(k.damp);
    p.setPredelayImmediately(k.predelayMs);
    p.setWidthImmediately(k.width);
    p.setDryWetImmediately(k.dryWet);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return p;
}

/// Renders `input` through `p` in host blocks of `block` samples, the switch
/// toggled at `toggleAt` (if non-zero) and every knob moved at `moveAt`.
Buffer render(rv::Reverb& p, const Buffer& input, std::size_t block, std::size_t toggleAt = 0, std::size_t moveAt = 0)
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
            p.setSize(0.9f);
            p.setDamp(0.8f);
            p.setPredelay(60.0f);
            p.setWidth(0.2f);
            p.setDryWet(0.8f);
        }
        p.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

/// The wet's impulse response, both channels (Dry/Wet 100%).
Buffer impulseResponse(const rv::Settings& settings, Knobs k, std::size_t n, float sampleRate = rate)
{
    k.dryWet = 1.0f;
    auto p = prepared(settings, k, sampleRate);
    Buffer b{2, n};
    b.channel(0)[0] = 1.0f;
    b.channel(1)[0] = 1.0f;
    anoesis::dsp::processInChunks(p, b.block(), 4096);
    return b;
}

/// T60 from the Schroeder integral of both channels' energy: three times the
/// time from -5 to -25 dB (T20).
double decaySeconds(const Buffer& ir, float sampleRate)
{
    const auto n = ir.numSamples();
    std::vector<double> edc(n + 1, 0.0);
    for (std::size_t i = n; i-- > 0;)
    {
        const double l = ir.channel(0)[i];
        const double r = ir.channel(1)[i];
        edc[i] = edc[i + 1] + (l * l) + (r * r);
    }
    const double total = edc[0];
    std::size_t at5 = 0;
    std::size_t at25 = 0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double db = 10.0 * std::log10(edc[i] / total);
        if (at5 == 0 && db <= -5.0)
        {
            at5 = i;
        }
        if (db <= -25.0)
        {
            at25 = i;
            break;
        }
    }
    return 3.0 * static_cast<double>(at25 - at5) / static_cast<double>(sampleRate);
}

/// A spread of settings: every value of every candidate axis appears at least
/// once.
std::vector<rv::Settings> settingsSpread()
{
    std::vector<rv::Settings> all;
    all.push_back({});
    all.push_back({
        .topology = rv::Topology::combs,
        .sizeLaw = rv::SizeLaw::feedback,
        .dampLaw = rv::DampLaw::coefficient,
        .input = rv::Input::mono,
    });
    all.push_back({.topology = rv::Topology::plate, .dampLaw = rv::DampLaw::cutoff, .level = rv::Level::none});
    all.push_back({
        .topology = rv::Topology::fdn,
        .input = rv::Input::mono,
        .level = rv::Level::half,
        .modulated = false,
        .scaleToRate = false,
    });
    all.push_back({
        .topology = rv::Topology::plate,
        .modulated = false,
        .mixLaw = rv::MixLaw::equalPower,
        .predelayChange = rv::PredelayChange::ramp,
    });
    all.push_back(
        {.topology = rv::Topology::combs, .loopUpdate = rv::LoopUpdate::hostSample, .switching = rv::Switching::skip});
    all.push_back({.fadeWrites = false, .rampSeconds = 0.0f, .flushBelow = 0.0f});
    all.push_back({.topology = rv::Topology::plate, .sizeLaw = rv::SizeLaw::feedback, .flushBelow = 0x1p-50f});
    all.push_back({.topology = rv::Topology::fdn, .dampLaw = rv::DampLaw::decayRatio});
    return all;
}

} // namespace

TEST_CASE("Reverb candidates: the laws", "[reverb]")
{
    SECTION("Size: T60 exponential between its ends; the feedback law's 0.7 to 0.98")
    {
        const rv::Settings s;
        CHECK_THAT(rv::decaySecondsFor(s, 0.0f), WithinRel(0.6f, 1e-6f));
        CHECK_THAT(rv::decaySecondsFor(s, 1.0f), WithinRel(10.7f, 1e-5f));
        CHECK_THAT(rv::decaySecondsFor(s, 0.5f), WithinRel(std::sqrt(0.6f * 10.7f), 1e-5f));
        CHECK_THAT(rv::feedbackGainFor(0.0f), WithinULP(0.7f, 0));
        CHECK_THAT(rv::feedbackGainFor(1.0f), WithinRel(0.98f, 1e-6f));
    }
    SECTION("A pass's gain decays 60 dB over T60")
    {
        for (const float length : {557.0f, 1617.0f, 4453.0f})
        {
            const float g = rv::gainForDecay(length, rate, 2.0f);
            const double passes = 2.0 * rate / static_cast<double>(length);
            CHECK_THAT(std::pow(static_cast<double>(g), passes), WithinRel(1e-3, 1e-4));
        }
    }
    SECTION("The absorbent filter: its DC and Nyquist gains")
    {
        for (const auto& [g0, gn] : {std::pair{0.9f, 0.5f}, std::pair{0.99f, 0.99f}, std::pair{0.7f, 0.01f}})
        {
            const auto f = rv::absorbent(g0, gn);
            CHECK_THAT(f.b / (1.0f - f.a), WithinRel(g0, 1e-6f));
            CHECK_THAT(f.b / (1.0f + f.a), WithinRel(gn, 1e-5f));
        }
    }
    SECTION("The shelf: its DC and Nyquist gains, and half the boost in dB near the crossover")
    {
        const float t = std::tan(std::numbers::pi_v<float> * 2000.0f / rate);
        const float pole = (1.0f - t) / (1.0f + t);
        const auto f = rv::shelf(0.9f, 0.2f, pole);
        CHECK_THAT((f.b + f.b1) / (1.0f - f.a), WithinRel(0.9f, 1e-5f));
        CHECK_THAT((f.b - f.b1) / (1.0f + f.a), WithinRel(0.2f, 1e-5f));
        // At the crossover the lowpass is 1/sqrt(2) at 45 degrees: |0.2 + 0.7 LP|.
        const double w = 2.0 * std::numbers::pi * 2000.0 / rate;
        const std::complex<double> z{std::cos(w), -std::sin(w)};
        const auto h =
            (static_cast<double>(f.b) + (static_cast<double>(f.b1) * z)) / (1.0 - (static_cast<double>(f.a) * z));
        const std::complex<double> lp{0.5, -0.5};
        CHECK_THAT(std::abs(h), WithinRel(std::abs(0.2 + (0.7 * lp)), 1e-4));
    }
    SECTION("Damp 0 is a pure gain under every law but the cutoff's, whose pole isn't 0")
    {
        for (const auto law : {rv::DampLaw::decayShelf, rv::DampLaw::decayRatio, rv::DampLaw::coefficient})
        {
            const auto f = rv::loopFilterFor({.dampLaw = law}, 0.93f, 0.0f, rate);
            CHECK_THAT(f.a, WithinULP(0.0f, 0));
            CHECK_THAT(f.b1, WithinULP(0.0f, 0));
            CHECK_THAT(f.b, WithinULP(0.93f, 0));
        }
        CHECK(rv::loopFilterFor({.dampLaw = rv::DampLaw::cutoff}, 0.93f, 0.0f, rate).a > 0.05f);
    }
    SECTION("The ratio laws: at Damp 10 the Nyquist pass gain is g0^16, at every rate")
    {
        for (const auto law : {rv::DampLaw::decayShelf, rv::DampLaw::decayRatio})
        {
            for (const float r : {44100.0f, 96000.0f})
            {
                const auto f = rv::loopFilterFor({.dampLaw = law}, 0.95f, 1.0f, r);
                CHECK_THAT((f.b - f.b1) / (1.0f + f.a), WithinRel(std::pow(0.95f, 16.0f), 1e-3f));
            }
        }
    }
    SECTION("The Hadamard matrix is orthogonal: it keeps a vector's energy, and twice is the identity")
    {
        std::array<float, 8> v{0.3f, -1.2f, 0.7f, 2.0f, -0.4f, 0.05f, 1.1f, -0.9f};
        const auto original = v;
        double before = 0.0;
        for (const float x : v)
        {
            before += static_cast<double>(x) * x;
        }
        rv::hadamard8(v);
        double after = 0.0;
        for (const float x : v)
        {
            after += static_cast<double>(x) * x;
        }
        CHECK_THAT(after, WithinRel(before, 1e-6));
        rv::hadamard8(v);
        for (std::size_t k = 0; k < 8; ++k)
        {
            CHECK_THAT(v[k], WithinAbs(original[k], 1e-6));
        }
    }
}

TEST_CASE("Reverb candidates: Dry/Wet 0 is the input to the bit", "[reverb]")
{
    const auto input = stereoNoise(6000, 0.5f, 3);
    for (const auto& settings : settingsSpread())
    {
        auto p = prepared(settings, {.size = 0.8f, .predelayMs = 30.0f, .dryWet = 0.0f});
        CHECK(bitIdentical(render(p, input, 512), input));
    }
}

TEST_CASE("Reverb candidates: the decay follows the law in every topology", "[reverb]")
{
    // Size 0.3 under decayTime is 0.6 x (10.7 / 0.6)^0.3 = 1.42 s. Damp 0 and
    // no modulation, so every loop decays at its gain alone.
    const rv::Settings defaults;
    const float expected = rv::decaySecondsFor(defaults, 0.3f);
    for (const auto topology : {rv::Topology::combs, rv::Topology::fdn, rv::Topology::plate})
    {
        INFO("topology " << static_cast<int>(topology));
        const rv::Settings s{.topology = topology, .modulated = false};
        const auto ir = impulseResponse(s, {.size = 0.3f, .damp = 0.0f}, 72000);
        CHECK_THAT(decaySeconds(ir, rate), WithinRel(static_cast<double>(expected), 0.1));
    }
    SECTION("And under the feedback law, the combs' decay follows their lengths: 0.6 s at Size 0")
    {
        // g = 0.7 on combs averaging 31.2 ms: 3 x 0.0312 / -log10(0.7) = 0.60 s.
        const auto ir = impulseResponse({.topology = rv::Topology::combs, .sizeLaw = rv::SizeLaw::feedback},
                                        {.size = 0.0f, .damp = 0.0f}, 48000);
        CHECK_THAT(decaySeconds(ir, rate), WithinRel(0.6, 0.15));
    }
}

TEST_CASE("Reverb candidates: PreDelay delays the wet by whole samples", "[reverb]")
{
    // Unmodulated topologies are time-invariant, so the wet at PreDelay
    // 100 ms is the wet at 0 delayed by 4800 samples, to the bit.
    const auto input = stereoNoise(12000, 0.5f, 9);
    for (const auto topology : {rv::Topology::combs, rv::Topology::fdn, rv::Topology::plate})
    {
        const rv::Settings s{.topology = topology, .modulated = false};
        auto none = prepared(s, {.predelayMs = 0.0f, .dryWet = 1.0f});
        auto later = prepared(s, {.predelayMs = 100.0f, .dryWet = 1.0f});
        const auto a = render(none, input, 512);
        const auto b = render(later, input, 512);
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 0; i < 4800; ++i)
            {
                REQUIRE_THAT(b.channel(c)[i], WithinULP(0.0f, 0));
            }
            for (std::size_t i = 4800; i < 12000; ++i)
            {
                REQUIRE_THAT(b.channel(c)[i], WithinULP(a.channel(c)[i - 4800], 0));
            }
        }
    }
}

TEST_CASE("Reverb candidates: stable at the extremes, at every rate", "[reverb]")
{
    for (const float r : {44100.0f, 96000.0f, 192000.0f})
    {
        for (const auto topology : {rv::Topology::combs, rv::Topology::fdn, rv::Topology::plate})
        {
            for (const auto law : {rv::SizeLaw::decayTime, rv::SizeLaw::feedback})
            {
                INFO("rate " << r << " topology " << static_cast<int>(topology) << " law " << static_cast<int>(law));
                auto p =
                    prepared({.topology = topology, .sizeLaw = law}, {.size = 1.0f, .damp = 0.0f, .dryWet = 1.0f}, r);
                const auto n = static_cast<std::size_t>(0.4f * r);
                const auto out = render(p, stereoNoise(n, 1.0f, 17), 4096);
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

TEST_CASE("Reverb candidates: silence and mono", "[reverb]")
{
    SECTION("Silence in gives exact silence out, and the reverb is at rest")
    {
        for (const auto& settings : settingsSpread())
        {
            auto p = prepared(settings, {.size = 1.0f, .dryWet = 0.5f});
            const Buffer zero{2, 4096};
            CHECK(bitIdentical(render(p, zero, 512), zero));
            CHECK(p.isAtRest());
        }
    }
    SECTION("After a signal, at rest within 5 s at Size 0 when flushed below 2^-50 (the plate: 4.6 s)")
    {
        for (const auto topology : {rv::Topology::combs, rv::Topology::fdn, rv::Topology::plate})
        {
            auto p = prepared({.topology = topology, .flushBelow = 0x1p-50f}, {.size = 0.0f, .damp = 0.5f});
            Buffer x{2, (5 * 48000) + 4800};
            const auto tone = stereoSine(300.0, 0.9, 4800);
            for (std::size_t c = 0; c < 2; ++c)
            {
                std::ranges::copy(tone.channel(c), x.channel(c).begin());
            }
            static_cast<void>(render(p, x, 4096));
            CHECK(p.isAtRest());
        }
    }
    SECTION("A mono input stays mono at Width 0")
    {
        const auto mono = monoBuffer(anoesis::test::sine(523.0, rate, 8192, 0.6));
        for (const auto& settings : settingsSpread())
        {
            auto narrow = prepared(settings, {.width = 0.0f, .dryWet = 0.6f});
            const auto out = render(narrow, mono, 512);
            for (std::size_t i = 0; i < out.numSamples(); ++i)
            {
                REQUIRE_THAT(out.channel(0)[i], WithinULP(out.channel(1)[i], 0));
            }
            auto wide = prepared(settings, {.width = 1.0f, .dryWet = 0.6f});
            const auto spread = render(wide, mono, 512);
            CHECK(std::fabs(spread.channel(0)[7000] - spread.channel(1)[7000]) > 1e-5f);
        }
    }
}

TEST_CASE("Reverb candidates: the switch", "[reverb]")
{
    const auto input = stereoSine(220.0, 0.5, 8192);
    const Knobs k{.size = 0.6f, .predelayMs = 20.0f, .dryWet = 0.5f};
    SECTION("Off, it is the input to the bit")
    {
        for (const auto switching : {rv::Switching::skip, rv::Switching::crossfade})
        {
            auto p = prepared({.switching = switching}, k);
            p.setEnabledImmediately(false);
            CHECK(bitIdentical(render(p, input, 512), input));
        }
    }
    SECTION("Skip: switching on renders as a fresh processor from that sample")
    {
        auto p = prepared({.switching = rv::Switching::skip}, k);
        p.setEnabledImmediately(false);
        const auto out = render(p, input, 512, 3000);
        auto fresh = prepared({.switching = rv::Switching::skip}, k);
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
        auto p = prepared({.switching = rv::Switching::crossfade}, k);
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

TEST_CASE("Reverb candidates: the loops' grid settles on the per-sample filters", "[reverb]")
{
    const auto input = stereoNoise(4096, 0.3f, 4);
    auto grid = prepared({.loopUpdate = rv::LoopUpdate::grid}, {.size = 0.2f, .damp = 0.1f});
    auto each = prepared({.loopUpdate = rv::LoopUpdate::hostSample}, {.size = 0.2f, .damp = 0.1f});
    static_cast<void>(render(grid, input, 512));
    static_cast<void>(render(each, input, 512));
    grid.setSize(0.9f);
    grid.setDamp(0.7f);
    each.setSize(0.9f);
    each.setDamp(0.7f);
    // The 10 ms ramps (480 samples), then the next grid point.
    static_cast<void>(render(grid, input, 512));
    static_cast<void>(render(each, input, 512));
    const auto a = grid.loops();
    const auto b = each.loops();
    REQUIRE(a.size() == b.size());
    for (std::size_t k = 0; k < a.size(); ++k)
    {
        CHECK_THAT(a[k].filter.a, WithinULP(b[k].filter.a, 0));
        CHECK_THAT(a[k].filter.b, WithinULP(b[k].filter.b, 0));
    }
    CHECK_THAT(grid.inputGain(), WithinULP(each.inputGain(), 0));
}

TEST_CASE("Reverb candidates: the levels agree at Size 0 and part above it", "[reverb]")
{
    for (const auto topology : {rv::Topology::combs, rv::Topology::fdn, rv::Topology::plate})
    {
        std::array<float, 3> atZero{};
        std::array<float, 3> atTop{};
        const std::array<rv::Level, 3> levels{rv::Level::power, rv::Level::half, rv::Level::none};
        for (std::size_t k = 0; k < levels.size(); ++k)
        {
            const auto level = levels[k];
            atZero[k] = prepared({.topology = topology, .level = level}, {.size = 0.0f}).inputGain();
            atTop[k] = prepared({.topology = topology, .level = level}, {.size = 1.0f}).inputGain();
        }
        CHECK_THAT(atZero[0], WithinRel(atZero[2], 1e-6f));
        CHECK_THAT(atZero[1], WithinRel(atZero[2], 1e-6f));
        CHECK(atTop[0] < atTop[1]);
        CHECK(atTop[1] < atTop[2]);
        CHECK_THAT(atTop[1], WithinRel(std::sqrt(atTop[0] * atTop[2]), 1e-5f));
    }
}

TEST_CASE("Reverb candidates: the output doesn't depend on the host's blocks", "[reverb]")
{
    const auto input = stereoSine(330.0, 0.8, 9000);
    for (const auto& settings : settingsSpread())
    {
        const Knobs k{.size = 0.4f, .damp = 0.5f, .predelayMs = 12.0f, .width = 0.8f, .dryWet = 0.6f};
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

TEST_CASE("Reverb candidates: a ramp across the switch off and on doesn't depend on the blocks", "[reverb]")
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
                    p.setSize(0.9f);
                    p.setPredelay(150.0f);
                    p.setDryWet(0.9f);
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

TEST_CASE("Reverb candidates: process doesn't allocate", "[reverb]")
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
            p.setSize(1.0f);
            p.setPredelay(200.0f);
            p.setDamp(1.0f);
            p.setEnabled(false);
            p.process(buffer.block());
            p.setEnabled(true);
            p.process(buffer.block());
            count = counter.count();
        }
        CHECK(count == 0);
    }
}

TEST_CASE("Reverb candidates: the lifecycle contract", "[reverb]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto& settings : settingsSpread())
    {
        const auto make = [&]
        {
            rv::Reverb p{settings};
            p.setSizeImmediately(0.7f);
            p.setDampImmediately(0.4f);
            p.setPredelayImmediately(25.0f);
            p.setWidthImmediately(0.8f);
            p.setDryWetImmediately(0.5f);
            return p;
        };
        CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
    }
}
