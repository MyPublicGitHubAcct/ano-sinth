// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the EQ's stage-1 candidates (M1.7 task 4; docs/dsp/eq.md): each
// law as defined, 0 dB the input to the bit, the processor's response
// against its closed form, the shapes and what the frequency means, the
// normalizations, stability up to the top of TrebleFreq at every rate,
// silence, mono, the switch and the mode change, the output against the
// host's block size, allocation and the lifecycle contract. The measurements
// that compare the candidates are in eq_report.cpp.

#include "eq_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/measure.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace eq = anoesis::test::eq;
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

struct Knobs
{
    float bass = 0.0f;
    float bassHz = 110.0f;
    float treble = 0.0f;
    float trebleHz = 3520.0f;
    bool twoPole = false;
};

eq::Equalizer prepared(const eq::Settings& settings, const Knobs& k, std::size_t maxBlock = 4096,
                       float sampleRate = rate)
{
    eq::Equalizer e{settings};
    e.setBassImmediately(k.bass);
    e.setBassFrequencyImmediately(k.bassHz);
    e.setTrebleImmediately(k.treble);
    e.setTrebleFrequencyImmediately(k.trebleHz);
    e.setTwoPoleImmediately(k.twoPole);
    e.prepare({.sampleRate = sampleRate, .maxBlockSize = maxBlock, .numChannels = 2});
    return e;
}

/// Renders `input` through `e` in host blocks of `block` samples, the switch
/// toggled at `toggleAt`, every knob moved at `moveAt` and the mode toggled
/// at `modeAt` (each if non-zero).
Buffer render(eq::Equalizer& e, const Buffer& input, std::size_t block, std::size_t toggleAt = 0,
              std::size_t moveAt = 0, std::size_t modeAt = 0)
{
    Buffer out = input;
    auto const all = out.block();
    std::size_t at = 0;
    const auto n = out.numSamples();
    bool twoPole = false;
    while (at < n)
    {
        auto end = std::min(n, at + block);
        for (const auto event : {toggleAt, moveAt, modeAt})
        {
            if (event > at && event < end)
            {
                end = event;
            }
        }
        if (toggleAt != 0 && at == toggleAt)
        {
            e.setEnabled(!e.enabled());
        }
        if (moveAt != 0 && at == moveAt)
        {
            e.setBass(12.0f);
            e.setBassFrequency(600.0f);
            e.setTreble(9.0f);
            e.setTrebleFrequency(20000.0f);
        }
        if (modeAt != 0 && at == modeAt)
        {
            twoPole = !twoPole;
            e.setTwoPole(twoPole);
        }
        e.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

anoesis::test::MonoProcess monoProcess(const eq::Settings& settings, const Knobs& k, float sampleRate = rate)
{
    return [settings, k, sampleRate](std::span<const float> x)
    {
        auto e = prepared(settings, k, 4096, sampleRate);
        Buffer b{2, x.size()};
        std::ranges::copy(x, b.channel(0).begin());
        std::ranges::copy(x, b.channel(1).begin());
        anoesis::dsp::processInChunks(e, b.block(), 4096);
        return std::vector<float>(b.channel(0).begin(), b.channel(0).end());
    };
}

/// The closed form of the candidate's response at `hz`, normalization
/// included.
std::complex<float> closedForm(const eq::Settings& s, const Knobs& k, double hz, float sampleRate = rate)
{
    const bool two = k.twoPole;
    const auto bass = eq::bandFor(s, two, eq::Side::bass, eq::gainFor(k.bass), k.bassHz, sampleRate);
    const auto treble = eq::bandFor(s, two, eq::Side::treble, eq::gainFor(k.treble), k.trebleHz, sampleRate);
    const auto grids = eq::gridsFor(sampleRate);
    const double w = 2.0 * std::numbers::pi * hz / sampleRate;
    const std::complex<float> z1{std::polar(1.0, -w)};
    const std::complex<float> z2{std::polar(1.0, -2.0 * w)};
    return eq::normalizationFor(s, bass, treble, grids) * eq::bandResponse(s, bass, z1, z2) *
           eq::bandResponse(s, treble, z1, z2);
}

double gainDbAt(const eq::Settings& s, const Knobs& k, double hz, float sampleRate = rate)
{
    return 20.0 * std::log10(std::abs(closedForm(s, k, hz, sampleRate)));
}

/// Frequencies from `lowHz` up to (not past) `highHz`, each `ratio` above
/// the last.
std::vector<double> logSweep(double lowHz, double highHz, double ratio)
{
    std::vector<double> out;
    const auto count = static_cast<std::size_t>(std::floor(std::log(highHz / lowHz) / std::log(ratio))) + 1;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        out.push_back(lowHz * std::pow(ratio, static_cast<double>(i)));
    }
    return out;
}

/// A spread of settings: every value of every candidate axis appears at least
/// once.
std::vector<eq::Settings> settingsSpread()
{
    std::vector<eq::Settings> all;
    all.push_back({});
    all.push_back({.map = eq::Map::bilinear});
    all.push_back({.twoPoleShape = eq::Shape::added, .meaning = eq::Meaning::midpoint});
    all.push_back({.twoPoleShape = eq::Shape::cascade, .map = eq::Map::matched});
    all.push_back({.meaning = eq::Meaning::outerEnd, .map = eq::Map::unwarped});
    all.push_back(
        {.twoPoleShape = eq::Shape::cascade, .map = eq::Map::exponential, .normalization = eq::Normalization::none});
    all.push_back({.normalization = eq::Normalization::each, .switching = eq::Switching::skip});
    all.push_back({.normalization = eq::Normalization::larger, .modeChange = eq::ModeChange::hard});
    all.push_back({.normalization = eq::Normalization::loudness, .rampSeconds = 0.0f, .flushStates = false});
    all.push_back({.normalizationInterval = 1});
    all.push_back({.normalization = eq::Normalization::loudness, .normalizationInterval = 1});
    return all;
}

} // namespace

TEST_CASE("EQ candidates: the laws", "[eq]")
{
    SECTION("Bass and Treble: 0-15 dB, linear in the host value; 0 dB a gain of exactly 1")
    {
        CHECK_THAT(eq::boostDbFor(0.0f), WithinULP(0.0f, 0));
        CHECK_THAT(eq::boostDbFor(0.5f), WithinULP(7.5f, 0));
        CHECK_THAT(eq::boostDbFor(1.0f), WithinULP(15.0f, 0));
        CHECK_THAT(eq::gainFor(0.0f), WithinULP(1.0f, 0));
        CHECK_THAT(eq::gainFor(15.0f), WithinRel(std::pow(10.0f, 0.75f), 1e-6f));
    }
    SECTION("BassFreq and TrebleFreq: six octaves each, exponential")
    {
        CHECK_THAT(eq::bassHzFor(0.0f), WithinRel(13.75f, 1e-6f));
        CHECK_THAT(eq::bassHzFor(1.0f), WithinRel(880.0f, 1e-6f));
        CHECK_THAT(eq::bassHzFor(0.5f), WithinRel(110.0f, 1e-6f));
        CHECK_THAT(eq::trebleHzFor(0.0f), WithinRel(440.0f, 1e-6f));
        CHECK_THAT(eq::trebleHzFor(1.0f), WithinRel(28160.0f, 1e-6f));
        // The template converter's own form: 13.75 e^(4.1589 v).
        CHECK_THAT(eq::bassHzFor(0.3f), WithinRel(13.75f * std::exp(4.1589f * 0.3f), 1e-4f));
    }
    SECTION("The cutoff's ratio to the knob")
    {
        const float g = eq::gainFor(12.0f);
        for (const bool two : {false, true})
        {
            const float r = two ? std::sqrt(g) : g;
            CHECK_THAT(eq::cutoffRatio(eq::Meaning::corner, two, g), WithinULP(1.0f, 0));
            CHECK_THAT(eq::cutoffRatio(eq::Meaning::midpoint, two, g), WithinRel(std::sqrt(r), 1e-6f));
            CHECK_THAT(eq::cutoffRatio(eq::Meaning::outerEnd, two, g), WithinRel(r, 1e-6f));
        }
    }
    SECTION("The integrator's gain: prewarped and clamped, or not")
    {
        CHECK_THAT(eq::integratorGain(eq::Map::bilinear, 1000.0f, 48000.0f),
                   WithinRel(std::tan(std::numbers::pi_v<float> * 1000.0f / 48000.0f), 1e-6f));
        CHECK_THAT(eq::integratorGain(eq::Map::bilinear, 28160.0f, 48000.0f),
                   WithinRel(eq::integratorGain(eq::Map::bilinear, 0.49f * 48000.0f, 48000.0f), 1e-6f));
        CHECK_THAT(eq::integratorGain(eq::Map::unwarped, 28160.0f, 48000.0f),
                   WithinRel(std::numbers::pi_v<float> * 28160.0f / 48000.0f, 1e-6f));
    }
}

TEST_CASE("EQ candidates: the matched section meets the analog design at its three points", "[eq]")
{
    // DC, Nyquist and the midpoint (or fs/4, whichever is lower).
    for (const float fs : {44100.0f, 48000.0f, 96000.0f})
    {
        for (const auto side : {eq::Side::bass, eq::Side::treble})
        {
            for (const float cutoff : {20.0f, 300.0f, 5000.0f, 28160.0f})
            {
                for (const float db : {0.5f, 6.0f, 15.0f})
                {
                    const double g = eq::gainFor(db);
                    const auto c = eq::matchedSection(side, static_cast<float>(g), cutoff, fs);
                    const double wc = 2.0 * std::numbers::pi * cutoff;
                    const auto analog = [&](double om)
                    {
                        const double w2 = om * om;
                        return side == eq::Side::bass ? std::sqrt((w2 + (g * g * wc * wc)) / (w2 + (wc * wc)))
                                                      : std::sqrt(((g * g * w2) + (wc * wc)) / (w2 + (wc * wc)));
                    };
                    const auto digital = [&](double w)
                    {
                        return std::abs(eq::sectionResponse(eq::Map::matched, c, std::polar(1.0, -w)));
                    };
                    const double mid = side == eq::Side::bass ? wc * std::sqrt(g) : wc / std::sqrt(g);
                    const double wm = std::min(mid / fs, 0.5 * std::numbers::pi);
                    INFO(fs << " Hz, cutoff " << cutoff << ", " << db << " dB");
                    // 5e-4 at DC: a direct-form section's float coefficients
                    // round there, (b0 + b1) / (1 + a1) with 1 + a1 near 0 for a
                    // low pole (1.4e-4 at 20 Hz, 0.001 dB).
                    CHECK_THAT(digital(0.0), WithinRel(analog(0.0), 5e-4));
                    CHECK_THAT(digital(std::numbers::pi), WithinRel(analog(std::numbers::pi * fs), 1e-4));
                    CHECK_THAT(digital(wm), WithinRel(analog(wm * fs), 2e-4));
                }
            }
        }
    }
}

TEST_CASE("EQ candidates: at 0 dB the sound is unchanged, to the bit", "[eq]")
{
    // "If the Bass and Treble knob are both set to 0, the sound will be
    // unchanged" (p. 25): each band is the input plus a correction scaled by
    // G - 1, and every normalization is exactly 1 there.
    const auto input = stereoNoise(6000, 0.7f, 3);
    for (const auto& settings : settingsSpread())
    {
        for (const bool two : {false, true})
        {
            for (const auto& [bassHz, trebleHz] : {std::pair{13.75f, 28160.0f}, std::pair{880.0f, 440.0f}})
            {
                auto e = prepared(settings, {.bassHz = bassHz, .trebleHz = trebleHz, .twoPole = two});
                CHECK(bitIdentical(render(e, input, 512), input));
            }
        }
    }
}

TEST_CASE("EQ candidates: the processor's response is its closed form", "[eq]")
{
    const eq::Settings defaults;
    const std::vector<std::pair<eq::Settings, Knobs>> cases{
        {defaults, {.bass = 15.0f, .treble = 9.0f}},
        {defaults, {.bass = 6.0f, .bassHz = 880.0f, .treble = 15.0f, .trebleHz = 440.0f, .twoPole = true}},
        {
            {.twoPoleShape = eq::Shape::added, .meaning = eq::Meaning::midpoint},
            {.bass = 12.0f, .treble = 12.0f, .trebleHz = 12000.0f, .twoPole = true},
        },
        {
            {.meaning = eq::Meaning::outerEnd, .map = eq::Map::unwarped, .normalization = eq::Normalization::loudness},
            {.bass = 15.0f, .bassHz = 40.0f, .treble = 15.0f, .trebleHz = 28160.0f},
        },
        {
            {.map = eq::Map::exponential, .normalization = eq::Normalization::none},
            {.bass = 10.0f, .treble = 15.0f, .trebleHz = 20000.0f},
        },
        {
            {.map = eq::Map::matched, .normalization = eq::Normalization::loudness},
            {.bass = 15.0f, .bassHz = 30.0f, .treble = 15.0f, .trebleHz = 28160.0f},
        },
        {
            {.twoPoleShape = eq::Shape::cascade, .map = eq::Map::matched},
            {.bass = 9.0f, .treble = 15.0f, .trebleHz = 14000.0f, .twoPole = true},
        },
    };
    for (const auto& [settings, knobs] : cases)
    {
        const auto h = anoesis::test::impulseResponseSpectrum(monoProcess(settings, knobs), 131072);
        for (std::size_t bin = 55; bin < h.size(); bin += 297) // from 20 Hz
        {
            const double hz = static_cast<double>(bin) * rate / 131072.0;
            const auto expected = closedForm(settings, knobs, hz);
            INFO(hz << " Hz");
            // 1e-3 (0.009 dB): the float closed form cancels near DC, where
            // z^-1 is within float's rounding of 1 (0.002 dB at 20 Hz).
            REQUIRE_THAT(std::abs(h[bin]), WithinRel(static_cast<double>(std::abs(expected)), 1e-3));
        }
    }
}

TEST_CASE("EQ candidates: the shapes and what the frequency means", "[eq]")
{
    const eq::Settings none{.map = eq::Map::bilinear, .normalization = eq::Normalization::none};
    SECTION("1-pole: DC gain G for the bass, Nyquist gain G for the treble (bilinear)")
    {
        CHECK_THAT(gainDbAt(none, {.bass = 15.0f}, 0.0), WithinAbs(15.0, 1e-4));
        CHECK_THAT(gainDbAt(none, {.treble = 15.0f}, 24000.0), WithinAbs(15.0, 1e-4));
        CHECK_THAT(gainDbAt(none, {.bass = 15.0f}, 20000.0), WithinAbs(0.0, 0.01));
    }
    SECTION("The corner: the pole at the knob, |H| = sqrt((1 + G^2) / 2) there (1-pole)")
    {
        const double g = std::pow(10.0, 0.75);
        CHECK_THAT(gainDbAt(none, {.bass = 15.0f, .bassHz = 110.0f}, 110.0),
                   WithinAbs(20.0 * std::log10(std::sqrt((1.0 + (g * g)) / 2.0)), 0.01));
    }
    SECTION("The midpoint: half the boost at the knob, in either mode")
    {
        for (const bool two : {false, true})
        {
            const eq::Settings s{
                .meaning = eq::Meaning::midpoint,
                .map = eq::Map::bilinear,
                .normalization = eq::Normalization::none,
            };
            CHECK_THAT(gainDbAt(s, {.bass = 12.0f, .bassHz = 110.0f, .twoPole = two}, 110.0), WithinAbs(6.0, 1e-3));
            CHECK_THAT(gainDbAt(s, {.treble = 12.0f, .trebleHz = 2000.0f, .twoPole = two}, 2000.0),
                       WithinAbs(6.0, 1e-3));
            CHECK_THAT(gainDbAt(s, {.treble = 12.0f, .trebleHz = 15000.0f, .twoPole = two}, 15000.0),
                       WithinAbs(6.0, 1e-3));
        }
    }
    SECTION("2-pole is steeper: a larger slope at the same knob")
    {
        const auto slope = [&](bool two)
        {
            double most = 0.0;
            for (const double hz : logSweep(20.0, 4000.0, 1.05))
            {
                const Knobs k{.bass = 15.0f, .twoPole = two};
                most = std::max(most, (gainDbAt(none, k, hz) - gainDbAt(none, k, hz * 2.0)));
            }
            return most;
        };
        CHECK(slope(false) < 6.1);
        CHECK(slope(true) > 1.4 * slope(false));
    }
    SECTION("2-pole: the shelf is monotonic; the band added dips below 0 dB")
    {
        double shelfLeast = 100.0;
        double addedLeast = 100.0;
        const eq::Settings added{
            .twoPoleShape = eq::Shape::added,
            .map = eq::Map::bilinear,
            .normalization = eq::Normalization::none,
        };
        for (const double hz : logSweep(20.0, 20000.0, 1.02))
        {
            shelfLeast = std::min(shelfLeast, gainDbAt(none, {.bass = 15.0f, .twoPole = true}, hz));
            addedLeast = std::min(addedLeast, gainDbAt(added, {.bass = 15.0f, .twoPole = true}, hz));
        }
        CHECK(shelfLeast > -0.001);
        CHECK(addedLeast < -1.0);
    }
}

TEST_CASE("EQ candidates: the normalizations", "[eq]")
{
    const Knobs both{.bass = 15.0f, .bassHz = 110.0f, .treble = 9.0f, .trebleHz = 5000.0f};
    const Knobs overlap{.bass = 15.0f, .bassHz = 880.0f, .treble = 15.0f, .trebleHz = 440.0f};
    const auto densePeak = [](const eq::Settings& s, const Knobs& k)
    {
        double most = -1000.0;
        for (const double hz : logSweep(1.0, 24000.0, 1.01))
        {
            most = std::max(most, gainDbAt(s, k, hz));
        }
        return std::max(most, gainDbAt(s, k, 24000.0));
    };
    SECTION("each, larger: the formulas")
    {
        const float gb = eq::gainFor(15.0f);
        const float gt = eq::gainFor(9.0f);
        CHECK_THAT(gainDbAt({.normalization = eq::Normalization::each}, both, 0.0),
                   WithinAbs(20.0 * std::log10(1.0 / gt), 1e-3));
        CHECK_THAT(gainDbAt({.normalization = eq::Normalization::larger}, both, 0.0), WithinAbs(0.0, 1e-3));
        CHECK(gb > gt);
    }
    SECTION("peak: the response's largest gain is 0 dB, within the grid's resolution")
    {
        for (const bool two : {false, true})
        {
            for (const auto shape : {eq::Shape::shelf, eq::Shape::added, eq::Shape::cascade})
            {
                for (const auto& k : {both, overlap})
                {
                    Knobs kk = k;
                    kk.twoPole = two;
                    const double p = densePeak({.twoPoleShape = shape}, kk);
                    CHECK(p < 0.01);
                    CHECK(p > -0.1);
                }
            }
        }
    }
    SECTION("larger overshoots 0 dB where the bands overlap")
    {
        CHECK(densePeak({.normalization = eq::Normalization::larger}, overlap) > 3.0);
    }
}

TEST_CASE("EQ candidates: stable up to the top of TrebleFreq at every rate", "[eq]")
{
    for (const float fs : {44100.0f, 48000.0f, 96000.0f, 192000.0f})
    {
        const auto noise = stereoNoise(16384, 0.5f, 9);
        for (const auto map : {eq::Map::bilinear, eq::Map::unwarped, eq::Map::exponential, eq::Map::matched})
        {
            for (const bool two : {false, true})
            {
                for (const auto meaning : {eq::Meaning::corner, eq::Meaning::outerEnd})
                {
                    auto e = prepared(
                        {
                            .twoPoleShape = two && map == eq::Map::matched ? eq::Shape::cascade : eq::Shape::shelf,
                            .meaning = meaning,
                            .map = map,
                            .normalization = eq::Normalization::none,
                        },
                        {.bass = 15.0f, .bassHz = 13.75f, .treble = 15.0f, .trebleHz = 28160.0f, .twoPole = two}, 4096,
                        fs);
                    const auto out = render(e, noise, 512);
                    float peak = 0.0f;
                    for (std::size_t c = 0; c < 2; ++c)
                    {
                        for (const auto v : out.channel(c))
                        {
                            REQUIRE(std::isfinite(v));
                            peak = std::max(peak, std::fabs(v));
                        }
                    }
                    CHECK(peak < 30.0f);
                }
            }
        }
    }
}

TEST_CASE("EQ candidates: silence and mono", "[eq]")
{
    SECTION("Silence in gives exact silence out, and the EQ is at rest")
    {
        for (const auto& settings : settingsSpread())
        {
            auto e = prepared(settings, {.bass = 15.0f, .bassHz = 13.75f, .treble = 15.0f, .twoPole = true});
            const Buffer zero{2, 4096};
            CHECK(bitIdentical(render(e, zero, 512), zero));
            CHECK(e.isAtRest());
        }
    }
    SECTION("After a signal, at rest within 2 s (states flushed), at the lowest BassFreq")
    {
        for (const bool two : {false, true})
        {
            const eq::Settings defaults;
            auto e = prepared(defaults, {.bass = 15.0f, .bassHz = 13.75f, .treble = 15.0f, .twoPole = two});
            Buffer x{2, (2 * 48000) + 4800};
            const auto tone = stereoSine(60.0, 0.9, 4800);
            for (std::size_t c = 0; c < 2; ++c)
            {
                std::copy(tone.channel(c).begin(), tone.channel(c).end(), x.channel(c).begin());
            }
            static_cast<void>(render(e, x, 512));
            CHECK(e.isAtRest());
        }
    }
    SECTION("A mono input stays mono")
    {
        Buffer mono{2, 8192};
        const auto s = anoesis::test::sine(523.0, rate, 8192, 0.6);
        std::ranges::copy(s, mono.channel(0).begin());
        std::ranges::copy(s, mono.channel(1).begin());
        for (const auto& settings : settingsSpread())
        {
            auto e = prepared(settings, {.bass = 9.0f, .treble = 12.0f});
            const auto out = render(e, mono, 512, 0, 3000, 5000);
            for (std::size_t i = 0; i < out.numSamples(); ++i)
            {
                REQUIRE_THAT(out.channel(0)[i], WithinULP(out.channel(1)[i], 0));
            }
        }
    }
}

TEST_CASE("EQ candidates: the switch and the mode change", "[eq]")
{
    const auto input = stereoSine(220.0, 0.5, 8192);
    const Knobs k{.bass = 12.0f, .treble = 9.0f, .trebleHz = 5000.0f};
    const auto tail = [&](std::size_t from)
    {
        Buffer t{2, 8192 - from};
        for (std::size_t c = 0; c < 2; ++c)
        {
            std::copy(input.channel(c).begin() + static_cast<std::ptrdiff_t>(from), input.channel(c).end(),
                      t.channel(c).begin());
        }
        return t;
    };
    SECTION("Off, it is the input to the bit")
    {
        for (const auto switching : {eq::Switching::skip, eq::Switching::crossfade})
        {
            auto e = prepared({.switching = switching}, k);
            e.setEnabledImmediately(false);
            CHECK(bitIdentical(render(e, input, 512), input));
        }
    }
    SECTION("Skip: switching on renders as a fresh processor from that sample")
    {
        auto e = prepared({.switching = eq::Switching::skip}, k);
        e.setEnabledImmediately(false);
        const auto out = render(e, input, 512, 3000);
        auto fresh = prepared({.switching = eq::Switching::skip}, k);
        const auto expected = render(fresh, tail(3000), 512);
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = 3000; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(expected.channel(c)[i - 3000], 0));
            }
        }
    }
    SECTION("Crossfade: switched off, the input to the bit once the fade is done")
    {
        const eq::Settings defaults;
        auto e = prepared(defaults, k);
        const auto out = render(e, input, 512, 2000);
        const std::size_t fadeEnd = 2000 + static_cast<std::size_t>(0.01f * rate);
        for (std::size_t c = 0; c < 2; ++c)
        {
            CHECK(std::fabs(out.channel(c)[2000] - input.channel(c)[2000]) > 1e-3f);
            for (std::size_t i = fadeEnd; i < 8192; ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(input.channel(c)[i], 0));
            }
        }
    }
    SECTION("The mode change: 2-pole from empty filters at the sample (hard), or once its fade is done")
    {
        for (const auto change : {eq::ModeChange::hard, eq::ModeChange::crossfade})
        {
            auto e = prepared({.modeChange = change}, k);
            const auto out = render(e, input, 512, 0, 0, 3000);
            Knobs two = k;
            two.twoPole = true;
            auto fresh = prepared({.modeChange = change}, two);
            const auto expected = render(fresh, tail(3000), 512);
            const std::size_t from = change == eq::ModeChange::hard ? 3000 : 3000 + 480;
            for (std::size_t c = 0; c < 2; ++c)
            {
                for (std::size_t i = from; i < 8192; ++i)
                {
                    REQUIRE_THAT(out.channel(c)[i], WithinULP(expected.channel(c)[i - 3000], 0));
                }
            }
        }
    }
}

TEST_CASE("EQ candidates: the normalization's grid settles on the per-sample value", "[eq]")
{
    // After a knob's ramp, the grid's normalization reaches the value every
    // host sample computes within two grid intervals, and holds it.
    const auto input = stereoNoise(8192, 0.5f, 5);
    for (const auto law : {eq::Normalization::peak, eq::Normalization::loudness})
    {
        auto perSample = prepared({.normalization = law, .normalizationInterval = 1}, {.bass = 3.0f, .treble = 4.0f});
        auto grid = prepared({.normalization = law, .normalizationInterval = 32}, {.bass = 3.0f, .treble = 4.0f});
        const auto a = render(perSample, input, 512, 0, 1000);
        const auto b = render(grid, input, 512, 0, 1000);
        const std::size_t settled = 1000 + 480 + 64;
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = settled; i < 8192; ++i)
            {
                REQUIRE_THAT(b.channel(c)[i], WithinULP(a.channel(c)[i], 0));
            }
        }
    }
}

TEST_CASE("EQ candidates: the output doesn't depend on the host's blocks", "[eq]")
{
    const auto input = stereoNoise(9000, 0.5f, 11);
    for (const auto& settings : settingsSpread())
    {
        const Knobs k{.bass = 4.0f, .bassHz = 60.0f, .treble = 7.0f, .trebleHz = 2000.0f};
        auto reference = prepared(settings, k);
        const auto expected = render(reference, input, 4096, 6000, 1234, 2500);
        for (const std::size_t block : {std::size_t{1}, std::size_t{37}})
        {
            auto e = prepared(settings, k);
            INFO("block " << block);
            CHECK(bitIdentical(render(e, input, block, 6000, 1234, 2500), expected));
        }
    }
}

TEST_CASE("EQ candidates: process doesn't allocate", "[eq]")
{
    for (const auto& settings : settingsSpread())
    {
        auto e = prepared(settings, {.bass = 6.0f, .treble = 6.0f}, 512);
        Buffer buffer = stereoSine(110.0, 0.9, 512);
        std::size_t count = 0;
        {
            const anoesis::test::AllocationCounter counter;
            e.process(buffer.block());
            e.setBass(15.0f);
            e.setTrebleFrequency(20000.0f);
            e.setTwoPole(true);
            e.setEnabled(false);
            e.process(buffer.block());
            e.setEnabled(true);
            e.process(buffer.block());
            count = counter.count();
        }
        CHECK(count == 0);
    }
}

TEST_CASE("EQ candidates: the lifecycle contract", "[eq]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto& settings : settingsSpread())
    {
        for (const bool two : {false, true})
        {
            const auto make = [&]
            {
                eq::Equalizer e{settings};
                e.setBassImmediately(12.0f);
                e.setBassFrequencyImmediately(80.0f);
                e.setTrebleImmediately(8.0f);
                e.setTrebleFrequencyImmediately(6000.0f);
                e.setTwoPoleImmediately(two);
                return e;
            };
            CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
        }
    }
}
