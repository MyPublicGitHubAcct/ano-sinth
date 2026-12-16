// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The phaser report (M1.7 task 2, stage 1; docs/dsp/phaser.md): measures the
// candidates in phaser_candidates.hpp and prints the doc's tables.
//
//  1. The notches against Spread: first- and second-order stages.
//  2. The middle notch against the analog design: the warp and 2x or 1x.
//  3. Feedback's peaks against the analog design: the loop's two forms.
//  4. Level and the low end against Feedback: compensation, the highpass.
//  5. A sweep: spurs from the coefficients' update rate.
//  6. Dry/Wet: the notches' depth, linear or as depth.
//  7. Stereo: LR Offset and Width, on the wet or the output.
//  8. A knob step: the click, stepped or ramped.
//  9. The switch: the click at a toggle, skip against crossfade.
// 10. Silence: the time to exact zero, the states flushed or not.
//
// Hidden from the default run; run it in an optimised build (about 30 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[phaser-report]"
//
// CPU: the "[phaser]" benchmarks (tools/bench.sh "[phaser]").

#include "../filters/filter_control_support.hpp"
#include "phaser_candidates.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/measure.hpp>
#include <anoesis/test/signals.hpp>
#include <anoesis/test/spectrum.hpp>
#include <anoesis/test/window.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace ph = anoesis::test::phaser;
using anoesis::dsp::OversamplingFactor;
using anoesis::test::Buffer;
using anoesis::test::Complex;

namespace
{

constexpr float rate = 48000.0f;
constexpr std::size_t hostBlock = 512;
constexpr std::size_t responseSize = 65536;

std::string fixed(double x, int digits)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(digits) << x;
    return s.str();
}

std::string dbText(double db)
{
    if (!std::isfinite(db))
    {
        return db < 0.0 ? "exact 0" : "inf";
    }
    return fixed(db, 1);
}

double toDb(double ratio)
{
    return ratio > 0.0 ? 20.0 * std::log10(ratio) : -std::numeric_limits<double>::infinity();
}

double cents(double f, double reference)
{
    return 1200.0 * std::log2(f / reference);
}

struct Knobs
{
    float center = 5.0f;
    float spread = 0.0f;
    float offset = 0.0f;
    float width = 1.0f;
    float feedback = 0.0f;
    float dryWet = 0.5f;
    float lfoGain = 0.0f;
    float lfoHz = 0.5f;
};

ph::Phaser make(const ph::Settings& settings, const Knobs& k)
{
    ph::Phaser p{settings};
    p.setCenterImmediately(k.center);
    p.setSpreadImmediately(k.spread);
    p.setOffsetImmediately(k.offset);
    p.setWidthImmediately(k.width);
    p.setFeedbackImmediately(k.feedback);
    p.setDryWetImmediately(k.dryWet);
    p.setLfoGain(k.lfoGain);
    p.setLfoRateHz(k.lfoHz);
    p.prepare({.sampleRate = rate, .maxBlockSize = hostBlock, .numChannels = 2});
    return p;
}

/// Renders a stereo buffer in host blocks.
Buffer renderStereo(ph::Phaser& p, Buffer b)
{
    anoesis::dsp::processInChunks(p, b.block(), hostBlock);
    return b;
}

/// Renders a mono signal (on both channels) in host blocks; returns the left.
std::vector<float> renderMono(ph::Phaser& p, std::span<const float> x)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    b = renderStereo(p, std::move(b));
    return {b.channel(0).begin(), b.channel(0).end()};
}

anoesis::test::MonoProcess monoProcess(const ph::Settings& s, const Knobs& k)
{
    return [s, k](std::span<const float> x)
    {
        auto p = make(s, k);
        return renderMono(p, x);
    };
}

/// The phaser's own response, the round trip divided out: the spectrum of
/// its impulse response over that of Dry/Wet 0 (the same halfbands).
std::vector<Complex> response(const ph::Settings& s, const Knobs& k)
{
    auto h = anoesis::test::impulseResponseSpectrum(monoProcess(s, k), responseSize);
    Knobs dry = k;
    dry.dryWet = 0.0f;
    dry.feedback = 0.0f;
    const auto d = anoesis::test::impulseResponseSpectrum(monoProcess(s, dry), responseSize);
    for (std::size_t i = 0; i < h.size(); ++i)
    {
        h[i] /= d[i];
    }
    return h;
}

double binHz(std::size_t bin)
{
    return static_cast<double>(bin) * static_cast<double>(rate) / static_cast<double>(responseSize);
}

// --- The analog design ---------------------------------------------------------------------------

/// The analog prototype of the candidate, unclamped: each stage
/// (w_k - s) / (w_k + s) or (s^2 - 2R w_k s + w_k^2) / (s^2 + 2R w_k s + w_k^2),
/// the loop A / (1 - k HP A), mixed.
Complex analog(const ph::Settings& s, const Knobs& k, double hz)
{
    const Complex jw{0.0, 2.0 * std::numbers::pi * hz};
    const double center = std::exp2(static_cast<double>(ph::centerLog2(k.center)));
    Complex a{1.0, 0.0};
    for (std::size_t i = 0; i < ph::numStages; ++i)
    {
        const double wk =
            2.0 * std::numbers::pi * center * std::exp2(static_cast<double>(ph::stageOctaves(i, k.spread)));
        if (s.order == ph::StageOrder::first)
        {
            a *= (wk - jw) / (wk + jw);
        }
        else
        {
            const double r = ph::secondOrderDamping;
            a *= ((jw * jw) - (2.0 * r * wk * jw) + (wk * wk)) / ((jw * jw) + (2.0 * r * wk * jw) + (wk * wk));
        }
    }
    const double kk = static_cast<double>(s.kMax) * k.feedback;
    Complex loop = a;
    if (s.loopHighpassHz > 0.0f)
    {
        const double wh = 2.0 * std::numbers::pi * s.loopHighpassHz;
        loop *= jw / (jw + wh);
    }
    const Complex wet =
        static_cast<double>(ph::compensationGain(s.compensation, static_cast<float>(kk))) * a / (1.0 - (kk * loop));
    const double w = k.dryWet;
    const double dryGain = s.mixLaw == ph::MixLaw::linear ? 1.0 - w : 1.0 - (0.5 * w);
    const double wetGain = s.mixLaw == ph::MixLaw::linear ? w : 0.5 * w;
    return dryGain + (wetGain * wet);
}

/// Local minima of |H| below `limit` (re 1) between 15 Hz and 20 kHz.
std::vector<double> notches(const std::vector<Complex>& h, double limit = 0.1)
{
    std::vector<double> out;
    for (std::size_t i = 2; binHz(i) < 20000.0; ++i)
    {
        const double m = std::abs(h[i]);
        if (binHz(i) > 15.0 && m < limit && m <= std::abs(h[i - 1]) && m < std::abs(h[i + 1]))
        {
            out.push_back(binHz(i));
        }
    }
    return out;
}

/// Local maxima of |H| (interior: 15 Hz to 20 kHz), parabolically
/// interpolated in dB: (frequency, dB).
std::vector<std::pair<double, double>> peaks(const std::vector<Complex>& h)
{
    std::vector<std::pair<double, double>> out;
    for (std::size_t i = 2; binHz(i) < 20000.0; ++i)
    {
        const double a = toDb(std::abs(h[i - 1]));
        const double b = toDb(std::abs(h[i]));
        const double c = toDb(std::abs(h[i + 1]));
        if (binHz(i) > 15.0 && b > a && b >= c && b > 3.0)
        {
            const double d = 0.5 * (a - c) / (a - (2.0 * b) + c);
            out.emplace_back(binHz(i) + (d * binHz(1)), b - (0.25 * (a - c) * d));
        }
    }
    return out;
}

/// The analog design's interior peaks, on the same grid, refined.
std::vector<std::pair<double, double>> analogPeaks(const ph::Settings& s, const Knobs& k)
{
    std::vector<Complex> h((responseSize / 2) + 1);
    for (std::size_t i = 0; i < h.size(); ++i)
    {
        h[i] = analog(s, k, binHz(i));
    }
    return peaks(h);
}

/// Golden-section search for the minimum of |H| in [lo, hi].
template <typename F>
double minimise(F magnitude, double lo, double hi)
{
    const double g = 0.5 * (std::sqrt(5.0) - 1.0);
    double a = std::log(lo);
    double b = std::log(hi);
    double c = b - (g * (b - a));
    double d = a + (g * (b - a));
    double fc = magnitude(std::exp(c));
    double fd = magnitude(std::exp(d));
    for (int i = 0; i < 40; ++i)
    {
        if (fc < fd)
        {
            b = d;
            d = c;
            fd = fc;
            c = b - (g * (b - a));
            fc = magnitude(std::exp(c));
        }
        else
        {
            a = c;
            c = d;
            fc = fd;
            d = a + (g * (b - a));
            fd = magnitude(std::exp(d));
        }
    }
    return std::exp(0.5 * (a + b));
}

std::string listHz(const std::vector<double>& fs)
{
    std::ostringstream s;
    s << fs.size() << ":";
    for (const auto f : fs)
    {
        s << " " << (f < 1000.0 ? fixed(f, 0) : fixed(f / 1000.0, 2) + "k");
    }
    return s.str();
}

// --- 1: the notches -----------------------------------------------------------------------------

void reportNotches()
{
    std::cout << "\n### 1. The notches against Spread (CenterFreq at 1 kHz, Dry/Wet 50%, no feedback, LFO off; "
                 "notches below -20 dB from 15 Hz to 20 kHz, measured; the analog design's in brackets)\n\n"
                 "| Stages | Spread | measured | analog |\n|---|---:|---|---|\n";
    for (const auto order : {ph::StageOrder::first, ph::StageOrder::second})
    {
        for (const float spread : {0.0f, 2.5f, 5.0f, 7.5f, 10.0f})
        {
            const ph::Settings s{.order = order};
            const Knobs k{.center = ph::centerUnitsFor(1000.0), .spread = spread};
            const auto h = response(s, k);
            std::vector<Complex> a(h.size());
            for (std::size_t i = 0; i < a.size(); ++i)
            {
                a[i] = analog(s, k, binHz(i));
            }
            std::cout << "| " << (order == ph::StageOrder::first ? "6 first-order" : "6 second-order") << " | "
                      << fixed(spread, 1) << " | " << listHz(notches(h)) << " | " << listHz(notches(a)) << " |\n";
        }
    }
}

// --- 2: the middle notch --------------------------------------------------------------------------

void reportMiddleNotch()
{
    std::cout << "\n### 2. The middle notch against the analog design's, cents (first-order, Dry/Wet 50%, "
                 "no feedback; the prewarp)\n\n"
                 "| Warp | Rate | Spread | 1 kHz | 5 kHz | 10 kHz | 15 kHz |\n|---|---|---:|---:|---:|---:|---:|\n";
    for (const float spread : {0.0f, 5.0f})
    {
        for (const auto factor : {OversamplingFactor::two, OversamplingFactor::none})
        {
            for (const auto warp : {ph::Warp::atCenter, ph::Warp::tan, ph::Warp::linear})
            {
                constexpr std::array<const char*, 3> warpNames{"at the centre", "at each stage", "none (linear)"};
                std::cout << "| " << warpNames.at(static_cast<std::size_t>(warp)) << " | "
                          << (factor == OversamplingFactor::two ? "2x" : "1x") << " | " << fixed(spread, 0) << " |";
                for (const double hz : {1000.0, 5000.0, 10000.0, 15000.0})
                {
                    const ph::Settings s{.factor = factor, .warp = warp};
                    const Knobs k{.center = ph::centerUnitsFor(hz), .spread = spread};
                    const double reference = minimise([&](double f) { return std::abs(analog(s, k, f)); }, hz / 1.25,
                                                      std::min(hz * 1.25, 23000.0));
                    const auto process = monoProcess(s, k);
                    const double found = minimise(
                        [&](double f)
                        { return anoesis::test::measureResponseAt(process, f, rate, 0.5, 2048, 8192).magnitude; },
                        hz / 1.25, std::min(hz * 1.25, 23000.0));
                    std::cout << " " << fixed(cents(found, reference), 1) << " |";
                }
                std::cout << "\n";
            }
        }
    }
}

// --- 3: feedback's peaks ---------------------------------------------------------------------------

void reportFeedbackPeaks()
{
    std::cout
        << "\n### 3. Feedback's peaks against the analog design (first-order, Spread 0, Feedback 100% "
           "= k 0.9, no loop highpass, wet alone; each interior peak: cents off the analog's / height in dB, analog "
           "+20.0)\n\n"
           "| Loop | Rate | 1 kHz: peaks | 8 kHz: peaks |\n|---|---|---|---|\n";
    for (const auto loop : {ph::Loop::delayFree, ph::Loop::unitDelay})
    {
        for (const auto factor : {OversamplingFactor::two, OversamplingFactor::none})
        {
            std::cout << "| " << (loop == ph::Loop::delayFree ? "delay-free" : "unit delay") << " | "
                      << (factor == OversamplingFactor::two ? "2x" : "1x") << " |";
            for (const double hz : {1000.0, 8000.0})
            {
                const ph::Settings s{.factor = factor, .loop = loop, .loopHighpassHz = 0.0f};
                const Knobs k{.center = ph::centerUnitsFor(hz), .feedback = 1.0f, .dryWet = 1.0f};
                const auto measured = peaks(response(s, k));
                const auto reference = analogPeaks(s, k);
                std::ostringstream cell;
                for (std::size_t i = 0; i < reference.size(); ++i)
                {
                    // The measured peak nearest the analog's.
                    double best = 0.0;
                    double height = 0.0;
                    double distance = std::numeric_limits<double>::infinity();
                    for (const auto& [f, db] : measured)
                    {
                        if (std::fabs(cents(f, reference[i].first)) < distance)
                        {
                            distance = std::fabs(cents(f, reference[i].first));
                            best = f;
                            height = db;
                        }
                    }
                    cell << (i > 0 ? "; " : " ") << fixed(reference[i].first, 0) << " Hz: "
                         << (best > 0.0 ? fixed(cents(best, reference[i].first), 1) + " / " + fixed(height, 1)
                                        : std::string{"none"});
                }
                cell << (measured.size() > reference.size()
                             ? " (+" + std::to_string(measured.size() - reference.size()) + " more)"
                             : "");
                std::cout << cell.str() << " |";
            }
            std::cout << "\n";
        }
    }
}

// --- 4: level and the low end ---------------------------------------------------------------------

void reportLevels()
{
    std::cout << "\n### 4. Level against Feedback (first-order, CenterFreq 1 kHz, Spread 0, Dry/Wet 50%): the gain "
                 "at 10 Hz, the highest below 200 Hz (and where), the highest peak, and the mean power gain from "
                 "20 Hz to 20 kHz, dB\n\n"
                 "| Feedback | Compensation | Loop highpass | 10 Hz | highest below 200 Hz | highest peak | "
                 "mean power |\n"
                 "|---:|---|---|---:|---:|---:|---:|\n";
    struct Row
    {
        float feedback;
        ph::Compensation compensation;
        float highpass;
    };
    using enum ph::Compensation;
    for (const auto& row : {
             Row{.feedback = 0.0f, .compensation = none, .highpass = 0.0f},
             Row{.feedback = 0.5f, .compensation = none, .highpass = 0.0f},
             Row{.feedback = 1.0f, .compensation = none, .highpass = 0.0f},
             Row{.feedback = 1.0f, .compensation = none, .highpass = 10.0f},
             Row{.feedback = 1.0f, .compensation = none, .highpass = 30.0f},
             Row{.feedback = 1.0f, .compensation = none, .highpass = 100.0f},
             Row{.feedback = 1.0f, .compensation = peak, .highpass = 0.0f},
             Row{.feedback = 1.0f, .compensation = peak, .highpass = 30.0f},
             Row{.feedback = 1.0f, .compensation = power, .highpass = 0.0f},
             Row{.feedback = 1.0f, .compensation = power, .highpass = 30.0f},
             Row{.feedback = 0.5f, .compensation = none, .highpass = 30.0f},
         })
    {
        const ph::Settings s{.compensation = row.compensation, .loopHighpassHz = row.highpass};
        const Knobs k{.center = ph::centerUnitsFor(1000.0), .feedback = row.feedback};
        const auto h = response(s, k);
        const auto at = [&](double hz)
        {
            return std::abs(h[static_cast<std::size_t>(std::lround(hz / binHz(1)))]);
        };
        double top = 0.0;
        double low = 0.0;
        double lowHz = 0.0;
        double power = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 1; binHz(i) < 20000.0; ++i)
        {
            const double m = std::abs(h[i]);
            if (binHz(i) < 200.0 && m > low)
            {
                low = m;
                lowHz = binHz(i);
            }
            if (binHz(i) >= 20.0)
            {
                top = std::max(top, m);
                power += m * m;
                ++count;
            }
        }
        constexpr std::array<const char*, 3> names{"none", "peak (1 - k)", "power sqrt(1 - k^2)"};
        std::cout << "| " << fixed(100.0 * row.feedback, 0) << "% | "
                  << names.at(static_cast<std::size_t>(row.compensation)) << " | "
                  << (row.highpass > 0.0f ? fixed(row.highpass, 0) + " Hz" : std::string{"none"}) << " | "
                  << dbText(toDb(at(10.0))) << " | " << dbText(toDb(low)) << " at " << fixed(lowHz, 0) << " Hz | "
                  << dbText(toDb(top)) << " | " << dbText(10.0 * std::log10(power / static_cast<double>(count)))
                  << " |\n";
    }
}

// --- 5: a sweep -----------------------------------------------------------------------------------

void reportSweep()
{
    constexpr std::size_t n = 65536 + 8192;
    const auto tone = anoesis::test::sine(1000.0, rate, n, 0.5);
    const auto window = anoesis::test::blackmanHarrisWindow(65536);
    std::cout << "\n### 5. A sweep: power more than 400 Hz from a 1 kHz tone, re the whole, dB, and the error "
                 "re the every-2x-sample update at 2 Hz (LFO Gain 2, Spread 3, Feedback 50%, Dry/Wet 50%, "
                 "CenterFreq 5)\n\n"
                 "| Stages | Update | LFO 0.5 Hz | LFO 2 Hz | LFO 8 Hz | error at 2 Hz |\n"
                 "|---|---|---:|---:|---:|---:|\n";
    for (const auto order : {ph::StageOrder::first, ph::StageOrder::second})
    {
        for (const auto& [name, update] : {
                 std::pair{"every 2x sample", ph::Update::innerSample},
                 std::pair{"every host sample", ph::Update::hostSample},
                 std::pair{"32-sample grid", ph::Update::grid},
             })
        {
            std::cout << "| " << (order == ph::StageOrder::first ? "first-order" : "second-order") << " | " << name
                      << " |";
            for (const float lfoHz : {0.5f, 2.0f, 8.0f})
            {
                auto p = make({.order = order, .update = update},
                              {.spread = 3.0f, .feedback = 0.5f, .lfoGain = 2.0f, .lfoHz = lfoHz});
                const auto y = renderMono(p, tone);
                const auto spectrum = anoesis::test::powerSpectrum(std::span{y}.subspan(8192, 65536), rate, window);
                double far = 0.0;
                double all = 0.0;
                for (std::size_t i = 0; i < spectrum.power.size(); ++i)
                {
                    all += spectrum.power[i];
                    far += std::fabs(spectrum.frequencyOf(i) - 1000.0) > 400.0 ? spectrum.power[i] : 0.0;
                }
                std::cout << " " << dbText(10.0 * std::log10(far / all)) << " |";
            }
            const Knobs k{.spread = 3.0f, .feedback = 0.5f, .lfoGain = 2.0f, .lfoHz = 2.0f};
            auto p = make({.order = order, .update = update}, k);
            auto q = make({.order = order, .update = ph::Update::innerSample}, k);
            const auto y = renderMono(p, tone);
            const auto reference = renderMono(q, tone);
            double err = 0.0;
            double sig = 0.0;
            for (std::size_t i = 8192; i < n; ++i)
            {
                err += (static_cast<double>(y[i]) - reference[i]) * (static_cast<double>(y[i]) - reference[i]);
                sig += static_cast<double>(reference[i]) * reference[i];
            }
            std::cout << " " << dbText(10.0 * std::log10(err / sig)) << " |\n";
        }
    }
}

// --- 6: Dry/Wet -----------------------------------------------------------------------------------

void reportDryWet()
{
    std::cout << "\n### 6. Dry/Wet: the deepest notch and the highest peak below 20 kHz, dB (first-order, "
                 "CenterFreq 1 kHz, Spread 0)\n\n"
                 "| Law | Feedback | 0% | 25% | 50% | 75% | 100% |\n|---|---:|---|---|---|---|---|\n";
    for (const auto law : {ph::MixLaw::linear, ph::MixLaw::depth})
    {
        for (const float fb : {0.0f, 0.5f})
        {
            std::cout << "| " << (law == ph::MixLaw::linear ? "linear" : "depth") << " | " << fixed(100.0 * fb, 0)
                      << "% |";
            for (const float w : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
            {
                const ph::Settings s{.mixLaw = law};
                const Knobs k{.center = ph::centerUnitsFor(1000.0), .feedback = fb, .dryWet = w};
                std::vector<Complex> h((responseSize / 2) + 1);
                for (std::size_t i = 0; i < h.size(); ++i)
                {
                    h[i] = analog(s, k, binHz(i));
                }
                double lo = std::numeric_limits<double>::infinity();
                double hi = 0.0;
                for (std::size_t i = 1; binHz(i) < 20000.0; ++i)
                {
                    if (binHz(i) >= 20.0)
                    {
                        lo = std::min(lo, std::abs(h[i]));
                        hi = std::max(hi, std::abs(h[i]));
                    }
                }
                std::cout << " " << dbText(toDb(lo)) << " / " << dbText(toDb(hi)) << " |";
            }
            std::cout << "\n";
        }
    }
}

// --- 7: stereo ------------------------------------------------------------------------------------

double correlation(const Buffer& b, std::size_t from)
{
    double lr = 0.0;
    double ll = 0.0;
    double rr = 0.0;
    for (std::size_t i = from; i < b.numSamples(); ++i)
    {
        const double l = b.channel(0)[i];
        const double r = b.channel(1)[i];
        lr += l * r;
        ll += l * l;
        rr += r * r;
    }
    return lr / std::sqrt(ll * rr);
}

void reportStereo()
{
    constexpr std::size_t n = 48000;
    anoesis::dsp::Random random{11};
    Buffer mono{2, n};
    Buffer wide{2, n};
    for (std::size_t i = 0; i < n; ++i)
    {
        const float v = 0.3f * random.nextBipolar();
        mono.channel(0)[i] = v;
        mono.channel(1)[i] = v;
        wide.channel(0)[i] = 0.3f * random.nextBipolar();
        wide.channel(1)[i] = 0.3f * random.nextBipolar();
    }
    std::cout << "\n### 7. Stereo: the output's L/R correlation (white noise in; CenterFreq 5, Spread 2, "
                 "Feedback 50%, Dry/Wet 50%, LFO off)\n\n"
                 "| Input | LR Offset | Width on | Width 0 | 50% | 100% |\n|---|---:|---|---:|---:|---:|\n";
    for (const auto& [input, x] : {std::pair{"mono", &mono}, std::pair{"stereo", &wide}})
    {
        for (const float offset : {0.0f, 5.0f, 10.0f})
        {
            for (const auto place : {ph::WidthPlace::wet, ph::WidthPlace::output})
            {
                std::cout << "| " << input << " | " << fixed(offset, 0) << " | "
                          << (place == ph::WidthPlace::wet ? "the wet" : "the output") << " |";
                for (const float w : {0.0f, 0.5f, 1.0f})
                {
                    auto p =
                        make({.widthPlace = place}, {.spread = 2.0f, .offset = offset, .width = w, .feedback = 0.5f});
                    std::cout << " " << fixed(correlation(renderStereo(p, *x), 4800), 3) << " |";
                }
                std::cout << "\n";
            }
        }
    }
}

// --- 8, 9: steps and the switch -------------------------------------------------------------------

/// A stereo render of `x` (on both channels): `before` applied, the first
/// `at` samples in host blocks, then `change` applied, the rest in host
/// blocks.
template <typename Before, typename Change>
Buffer renderAround(ph::Phaser& p, const std::vector<float>& x, std::size_t at, Before before, Change change)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    auto const all = b.block();
    before(p);
    std::size_t from = 0;
    while (from < x.size())
    {
        if (from == at)
        {
            change(p);
        }
        const auto end = std::min({from + hostBlock, x.size(), from < at ? at : x.size()});
        p.process(all.subBlock(from, end - from));
        from = end;
    }
    return b;
}

/// The click of a transition at `at` (the distortion report's measure):
/// energy above 1 kHz, re an instant unit step's, of the render less a 50 ms
/// raised-cosine crossfade from the steady output before (`from`) to the
/// steady output after (`to`).
double transitionClickDb(const Buffer& y, const Buffer& from, const Buffer& to, std::size_t at)
{
    namespace fc = anoesis::test::filter_control;
    static const double unit = []
    {
        std::vector<float> x(8192, 0.0f);
        std::fill(x.begin() + 4096, x.end(), 1.0f);
        return fc::energyAbove1k(x, 4096 + 32, rate);
    }();
    const auto fadeLength = static_cast<std::size_t>(0.05f * rate);
    double e = 0.0;
    for (std::size_t c = 0; c < 2; ++c)
    {
        std::vector<float> err(y.numSamples());
        for (std::size_t i = 0; i < y.numSamples(); ++i)
        {
            double lambda = 0.0;
            if (i >= at)
            {
                const double t = std::min(1.0, static_cast<double>(i - at) / static_cast<double>(fadeLength));
                lambda = 0.5 - (0.5 * std::cos(std::numbers::pi * t));
            }
            const double ref = ((1.0 - lambda) * from.channel(c)[i]) + (lambda * to.channel(c)[i]);
            err[i] = static_cast<float>(y.channel(c)[i] - ref);
        }
        e += fc::energyAbove1k(err, at + 32, rate) / (2.0 * unit);
    }
    return e > 0.0 ? 10.0 * std::log10(e) : -std::numeric_limits<double>::infinity();
}

void reportSteps()
{
    constexpr std::size_t n = 24576;
    constexpr std::size_t at = 16384;
    const auto x = anoesis::test::sine(220.0, rate, n, 0.5);
    const auto none = [](ph::Phaser&) {};
    struct Step
    {
        const char* name;
        Knobs before;
        Knobs after;
    };
    const Knobs base{.center = 3.0f, .spread = 2.0f, .offset = 5.0f, .feedback = 0.5f};
    auto const with = [&](auto f)
    {
        Knobs k = base;
        f(k);
        return k;
    };
    const std::vector<Step> steps{
        {.name = "CenterFreq 3 -> 7", .before = base, .after = with([](Knobs& k) { k.center = 7.0f; })},
        {.name = "Spread 2 -> 8", .before = base, .after = with([](Knobs& k) { k.spread = 8.0f; })},
        {.name = "LR Offset 5 -> -5", .before = base, .after = with([](Knobs& k) { k.offset = -5.0f; })},
        {.name = "Width 100 -> 0%", .before = base, .after = with([](Knobs& k) { k.width = 0.0f; })},
        {.name = "Feedback 50 -> 100%", .before = base, .after = with([](Knobs& k) { k.feedback = 1.0f; })},
        {.name = "Dry/Wet 50 -> 100%", .before = base, .after = with([](Knobs& k) { k.dryWet = 1.0f; })},
    };
    std::cout << "\n### 8. A knob step at a sample: the click (energy above 1 kHz re a unit step, dB; a 220 Hz "
                 "sine at -6 dBFS; CenterFreq 3, Spread 2, LR Offset 5, Feedback 50%, Dry/Wet 50%)\n\n"
                 "| Step | stepped | 10 ms ramp |\n|---|---:|---:|\n";
    for (const auto& step : steps)
    {
        std::cout << "| " << step.name << " |";
        for (const float ramp : {0.0f, 0.01f})
        {
            const ph::Settings s{.rampSeconds = ramp};
            auto steadyBefore = make(s, step.before);
            const auto from = renderAround(steadyBefore, x, at, none, none);
            auto steadyAfter = make(s, step.after);
            const auto to = renderAround(steadyAfter, x, at, none, none);
            auto p = make(s, step.before);
            const auto& a = step.after;
            const auto y = renderAround(p, x, at, none,
                                        [&](ph::Phaser& q)
                                        {
                                            q.setCenter(a.center);
                                            q.setSpread(a.spread);
                                            q.setOffset(a.offset);
                                            q.setWidth(a.width);
                                            q.setFeedback(a.feedback);
                                            q.setDryWet(a.dryWet);
                                        });
            std::cout << " " << dbText(transitionClickDb(y, from, to, at)) << " |";
        }
        std::cout << "\n";
    }
}

void reportSwitch()
{
    constexpr std::size_t n = 24576;
    constexpr std::size_t at = 16384;
    const auto x = anoesis::test::sine(220.0, rate, n, 0.5);
    const auto none = [](ph::Phaser&) {};
    const auto off = [](ph::Phaser& p)
    {
        p.setEnabled(false);
    };
    const auto startOff = [](ph::Phaser& p)
    {
        p.setEnabledImmediately(false);
    };
    const auto on = [](ph::Phaser& p)
    {
        p.setEnabled(true);
    };
    Buffer dry{2, n};
    std::ranges::copy(x, dry.channel(0).begin());
    std::ranges::copy(x, dry.channel(1).begin());
    std::cout << "\n### 9. The switch at a sample: the click (energy above 1 kHz re a unit step, dB; a 220 Hz sine "
                 "at -6 dBFS; CenterFreq 3, Dry/Wet 50%)\n\n"
                 "| Feedback | Switching | on -> off | off -> on |\n|---:|---|---:|---:|\n";
    for (const float fb : {0.0f, 0.9f})
    {
        for (const auto& [name, sw] :
             {std::pair{"skip", ph::Switching::skip}, std::pair{"10 ms crossfade", ph::Switching::crossfade}})
        {
            const Knobs k{.center = 3.0f, .feedback = fb};
            auto steadyOn = make({.switching = sw}, k);
            const auto onOut = renderAround(steadyOn, x, at, none, none);
            auto down = make({.switching = sw}, k);
            const auto yDown = renderAround(down, x, at, none, off);
            auto up = make({.switching = sw}, k);
            const auto yUp = renderAround(up, x, at, startOff, on);
            std::cout << "| " << fixed(100.0 * fb, 0) << "% | " << name << " | "
                      << dbText(transitionClickDb(yDown, onOut, dry, at)) << " | "
                      << dbText(transitionClickDb(yUp, dry, onOut, at)) << " |\n";
        }
    }
}

// --- 10: silence ----------------------------------------------------------------------------------

void reportSilence()
{
    constexpr std::size_t tone = 4800;
    constexpr std::size_t n = tone + (std::size_t{5} * 48000);
    std::vector<float> x(n, 0.0f);
    const auto s = anoesis::test::sine(220.0, rate, tone, 0.9);
    std::ranges::copy(s, x.begin());
    std::cout << "\n### 10. Silence: time from the input's end to exact zero out, ms, and the subnormal outputs "
                 "on the way (no FTZ; CenterFreq 3, Spread 2, Dry/Wet 50%, LFO Gain 5 at 0.5 Hz)\n\n"
                 "| Feedback | Loop highpass | States flushed | 2x | subnormals | 1x | subnormals |\n"
                 "|---:|---|---|---:|---:|---:|---:|\n";
    for (const float fb : {0.0f, 0.5f, 1.0f})
    {
        for (const float hp : {0.0f, 30.0f})
        {
            for (const bool flush : {true, false})
            {
                std::cout << "| " << fixed(100.0 * fb, 0) << "% | "
                          << (hp > 0.0f ? fixed(hp, 0) + " Hz" : std::string{"none"}) << " | " << (flush ? "yes" : "no")
                          << " |";
                for (const auto f : {OversamplingFactor::two, OversamplingFactor::none})
                {
                    auto p = make({.factor = f, .loopHighpassHz = hp, .flushStates = flush},
                                  {.center = 3.0f, .spread = 2.0f, .feedback = fb, .lfoGain = 5.0f});
                    const auto y = renderMono(p, x);
                    std::size_t last = 0;
                    std::size_t subnormals = 0;
                    for (std::size_t i = 0; i < n; ++i)
                    {
                        if (y[i] > 0.0f || y[i] < 0.0f)
                        {
                            last = i;
                            subnormals += std::fpclassify(y[i]) == FP_SUBNORMAL ? 1U : 0U;
                        }
                    }
                    std::cout << (last + 1 >= n ? std::string{" > 5000"}
                                                : " " + fixed(1000.0 * static_cast<double>(last + 1 - tone) / rate, 1))
                              << " | " << subnormals << " |";
                }
                std::cout << "\n";
            }
        }
    }
}

} // namespace

TEST_CASE("Phaser report: the stage-1 candidates", "[.][phaser-report]")
{
    std::cout << "## Phaser report (M1.7 task 2, stage 1)\n";
    reportNotches();
    reportMiddleNotch();
    reportFeedbackPeaks();
    reportLevels();
    reportSweep();
    reportDryWet();
    reportStereo();
    reportSteps();
    reportSwitch();
    reportSilence();
    SUCCEED();
}
