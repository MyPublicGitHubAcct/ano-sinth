// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The chorus/flanger report (M1.7 task 3, stage 1; docs/dsp/chorus.md):
// measures the candidates in chorus_candidates.hpp and prints the doc's
// tables.
//
//  1. The interpolators at a half-sample delay: the loss at high frequencies.
//  2. The interpolators under a sweep: the error re the sinc reference.
//  3. The LFO's update: the error re the exact sweep.
//  4. Depth's laws: the delay's range and the pitch it sweeps, the laws' and
//     measured.
//  5. Dual Mode: level and beating, against one stage.
//  6. Stereo: the phases, Dual and Width, the L/R correlation.
//  7. Feedback: the comb's peaks, notches and level.
//  8. A knob step: the click, stepped or ramped; Delay's three changes.
//  9. The switch: the click at a toggle, skip against crossfade.
// 10. Silence: the time to exact zero and to -120 dB, flushed or not.
//
// Hidden from the default run; run it in an optimised build (about 10 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[chorus-report]"
//
// CPU: the "[chorus]" benchmarks (tools/bench.sh "[chorus]").

#include "../filters/filter_control_support.hpp"
#include "chorus_candidates.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/measure.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <span>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ch = anoesis::test::chorus;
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

double powerDb(double ratio)
{
    return ratio > 0.0 ? 10.0 * std::log10(ratio) : -std::numeric_limits<double>::infinity();
}

const char* factorName(OversamplingFactor f)
{
    return f == OversamplingFactor::two ? "2x" : "1x";
}

const char* interpolationName(ch::Interpolation i)
{
    switch (i)
    {
    case ch::Interpolation::linear:
        return "linear";
    case ch::Interpolation::hermite:
        return "Hermite";
    case ch::Interpolation::sinc:
        return "sinc (32 taps)";
    }
    return "";
}

const char* lawName(ch::DepthLaw law)
{
    switch (law)
    {
    case ch::DepthLaw::offset:
        return "above Delay";
    case ch::DepthLaw::centre:
        return "about Delay";
    case ch::DepthLaw::proportional:
        return "in proportion";
    }
    return "";
}

struct Knobs
{
    float delay = 10.0f;
    float depth = 0.5f;
    float rateHz = 1.0f;
    float feedback = 0.0f;
    bool dual = false;
    float width = 1.0f;
    float dryWet = 0.5f;
};

ch::Chorus make(const ch::Settings& settings, const Knobs& k)
{
    ch::Chorus p{settings};
    p.setDelayImmediately(k.delay);
    p.setDepthImmediately(k.depth);
    p.setRateHz(k.rateHz);
    p.setFeedbackImmediately(k.feedback);
    p.setDualImmediately(k.dual);
    p.setWidthImmediately(k.width);
    p.setDryWetImmediately(k.dryWet);
    p.prepare({.sampleRate = rate, .maxBlockSize = hostBlock, .numChannels = 2});
    return p;
}

Buffer renderStereo(ch::Chorus& p, Buffer b)
{
    anoesis::dsp::processInChunks(p, b.block(), hostBlock);
    return b;
}

Buffer monoBuffer(std::span<const float> x)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    return b;
}

/// Renders a mono signal (on both channels) in host blocks; returns the left.
std::vector<float> renderMono(ch::Chorus& p, std::span<const float> x)
{
    const auto b = renderStereo(p, monoBuffer(x));
    return {b.channel(0).begin(), b.channel(0).end()};
}

anoesis::test::MonoProcess monoProcess(const ch::Settings& s, const Knobs& k)
{
    return [s, k](std::span<const float> x)
    {
        auto p = make(s, k);
        return renderMono(p, x);
    };
}

/// The error of `y` re `reference` from `from` on, in dB re the reference.
double errorDb(std::span<const float> y, std::span<const float> reference, std::size_t from)
{
    double e = 0.0;
    double r = 0.0;
    for (std::size_t i = from; i < y.size(); ++i)
    {
        const double d = static_cast<double>(y[i]) - reference[i];
        e += d * d;
        r += static_cast<double>(reference[i]) * reference[i];
    }
    return powerDb(e / r);
}

// --- 1-3: the interpolators and the LFO ------------------------------------------------------------

void reportHalfSample()
{
    std::cout << "\n### 1. The interpolators at a half-sample delay: the wet's gain re the round trip, dB "
                 "(Depth 0, wet alone, Delay 5 ms + half a sample of the line's rate)\n\n"
                 "| Interpolation | Rate | 1 kHz | 5 kHz | 10 kHz | 15 kHz | 20 kHz |\n"
                 "|---|---|---:|---:|---:|---:|---:|\n";
    for (const auto interpolation : {ch::Interpolation::linear, ch::Interpolation::hermite, ch::Interpolation::sinc})
    {
        for (const auto factor : {OversamplingFactor::two, OversamplingFactor::none})
        {
            const float inner = factor == OversamplingFactor::two ? 2.0f * rate : rate;
            const float delay = (std::round(0.005f * inner) + 0.5f) / inner * 1000.0f;
            const ch::Settings s{.factor = factor, .interpolation = interpolation};
            std::cout << "| " << interpolationName(interpolation) << " | " << factorName(factor) << " |";
            for (const double hz : {1000.0, 5000.0, 10000.0, 15000.0, 20000.0})
            {
                const auto wet = anoesis::test::measureResponseAt(
                    monoProcess(s, {.delay = delay, .depth = 0.0f, .dryWet = 1.0f}), hz, rate, 0.5, 8192, 16384);
                const auto dry =
                    anoesis::test::measureResponseAt(monoProcess(s, {.dryWet = 0.0f}), hz, rate, 0.5, 8192, 16384);
                std::cout << " " << fixed(toDb(wet.magnitude / dry.magnitude), 2) << " |";
            }
            std::cout << "\n";
        }
    }
}

void reportSweptInterpolation()
{
    constexpr std::size_t n = 48000;
    std::cout << "\n### 2. The interpolators under a sweep: the error re the sinc reference, dB re the signal "
                 "(a sine at -6 dBFS; Delay 5 ms, Depth 100%, Rate 2 Hz, wet alone, one stage; the LFO exact)\n\n"
                 "| Interpolation | Rate | 1 kHz | 5 kHz | 10 kHz | 15 kHz |\n|---|---|---:|---:|---:|---:|\n";
    const Knobs k{.delay = 5.0f, .depth = 1.0f, .rateHz = 2.0f, .dryWet = 1.0f};
    for (const auto interpolation : {ch::Interpolation::linear, ch::Interpolation::hermite})
    {
        for (const auto factor : {OversamplingFactor::two, OversamplingFactor::none})
        {
            std::cout << "| " << interpolationName(interpolation) << " | " << factorName(factor) << " |";
            for (const double hz : {1000.0, 5000.0, 10000.0, 15000.0})
            {
                const auto x = anoesis::test::sine(hz, rate, n, 0.5);
                const auto ref = monoProcess(
                    {
                        .factor = factor,
                        .interpolation = ch::Interpolation::sinc,
                        .lfoUpdate = ch::LfoUpdate::innerExact,
                    },
                    k)(x);
                const auto y = monoProcess(
                    {.factor = factor, .interpolation = interpolation, .lfoUpdate = ch::LfoUpdate::innerExact}, k)(x);
                std::cout << " " << dbText(errorDb(y, ref, 4800)) << " |";
            }
            std::cout << "\n";
        }
    }
}

void reportLfoUpdate()
{
    constexpr std::size_t n = 96000;
    std::cout << "\n### 3. The LFO's update: the error re the LFO at every 2x sample, dB re the signal "
                 "(a 1 kHz sine at -6 dBFS; Delay 5 ms, Depth 100%, wet alone, one stage, Hermite, 2x)\n\n"
                 "| Update | 0.5 Hz | 5 Hz | 27.5 Hz |\n|---|---:|---:|---:|\n";
    const auto x = anoesis::test::sine(1000.0, rate, n, 0.5);
    for (const auto& [name, update] : {
             std::pair{"every host sample, interpolated", ch::LfoUpdate::hostSample},
             std::pair{"every 32 host samples, interpolated (the library Lfo's grid)", ch::LfoUpdate::grid},
         })
    {
        std::cout << "| " << name << " |";
        for (const float hz : {0.5f, 5.0f, 27.5f})
        {
            const Knobs k{.delay = 5.0f, .depth = 1.0f, .rateHz = hz, .dryWet = 1.0f};
            const auto ref = monoProcess({.lfoUpdate = ch::LfoUpdate::innerExact}, k)(x);
            const auto y = monoProcess({.lfoUpdate = update}, k)(x);
            std::cout << " " << dbText(errorDb(y, ref, 4800)) << " |";
        }
        std::cout << "\n";
    }
}

// --- 4: Depth's laws ------------------------------------------------------------------------------

/// The frequency of a sine through the effect, from its upward zero
/// crossings (interpolated): the lowest and highest over [from, end).
std::pair<double, double> pitchRange(std::span<const float> y, std::size_t from)
{
    double lo = std::numeric_limits<double>::infinity();
    double hi = 0.0;
    double previous = -1.0;
    for (std::size_t i = from; i + 1 < y.size(); ++i)
    {
        if (y[i] <= 0.0f && y[i + 1] > 0.0f)
        {
            const double t = static_cast<double>(i) + (y[i] / (static_cast<double>(y[i]) - y[i + 1]));
            if (previous > 0.0)
            {
                const double f = static_cast<double>(rate) / (t - previous);
                lo = std::min(lo, f);
                hi = std::max(hi, f);
            }
            previous = t;
        }
    }
    return {lo, hi};
}

std::string centsText(double ratio)
{
    if (ratio <= 0.0)
    {
        return "reverses";
    }
    const double c = 1200.0 * std::log2(ratio);
    return (c >= 0.0 ? "+" : "") + fixed(c, 0);
}

void reportDepthLaws()
{
    struct Row
    {
        const char* name;
        Knobs knobs;
    };
    const std::vector<Row> rows{
        {
            .name = "vibrato (p. 30): Delay 1 ms, Depth 100%, 5 Hz",
            .knobs = {.delay = 1.0f, .depth = 1.0f, .rateHz = 5.0f, .dryWet = 1.0f},
        },
        {
            .name = "a pad (Attack): Delay 16 ms, Depth 50%, 0.22 Hz",
            .knobs = {.delay = 16.0f, .depth = 0.5f, .rateHz = 0.22f, .dryWet = 1.0f},
        },
        {
            .name = "a flanger: Delay 3 ms, Depth 50%, 0.3 Hz",
            .knobs = {.delay = 3.0f, .depth = 0.5f, .rateHz = 0.3f, .dryWet = 1.0f},
        },
        {
            .name = "the top: Delay 40 ms, Depth 100%, 27.5 Hz",
            .knobs = {.delay = 40.0f, .depth = 1.0f, .rateHz = 27.5f, .dryWet = 1.0f},
        },
    };
    std::cout << "\n### 4. Depth's laws: the delay's range, and the pitch's swing in cents: the law's (a sine LFO), "
                 "then measured on a 1 kHz sine through the wet (zero crossings, so averaged over a cycle)\n\n"
                 "| Setting | Law | delay, ms | the law's swing | measured |\n|---|---|---|---|---|\n";
    for (const auto& row : rows)
    {
        for (const auto law : {ch::DepthLaw::offset, ch::DepthLaw::centre, ch::DepthLaw::proportional})
        {
            const auto& k = row.knobs;
            const float lo = ch::delayAt(law, 10.0f, k.delay, k.depth, -1.0f);
            const float hi = ch::delayAt(law, 10.0f, k.delay, k.depth, 1.0f);
            // The sweep's slope at its fastest: half the range times 2 pi f
            // (the floor cuts the centre law's range, not its slope).
            const double half =
                0.5 * static_cast<double>(law == ch::DepthLaw::centre ? 10.0f * k.depth : hi - lo) * 0.001;
            const double slope = half * 2.0 * std::numbers::pi * static_cast<double>(k.rateHz);
            const std::size_t n = static_cast<std::size_t>(rate * std::max(1.2f / k.rateHz, 0.5f)) + 9600;
            const auto x = anoesis::test::sine(1000.0, rate, n, 0.5);
            const auto y = monoProcess({.depthLaw = law}, k)(x);
            const auto [fLo, fHi] = pitchRange(y, 9600);
            std::cout << "| " << row.name << " | " << lawName(law) << " | " << fixed(lo, 2) << "-" << fixed(hi, 2)
                      << " | " << centsText(1.0 - slope) << " / " << centsText(1.0 + slope) << " | "
                      << centsText(fLo / 1000.0) << " / " << centsText(fHi / 1000.0) << " |\n";
        }
    }
    // The triangle: a constant detune that flips sign at its corners.
    const Knobs k{.delay = 1.0f, .depth = 1.0f, .rateHz = 5.0f, .dryWet = 1.0f};
    const double slope = 0.5 * 10.0 * 0.001 * 4.0 * 5.0;
    const auto x = anoesis::test::sine(1000.0, rate, 48000 + 9600, 0.5);
    const auto y = monoProcess({.lfoShape = ch::LfoShape::triangle}, k)(x);
    const auto [fLo, fHi] = pitchRange(y, 9600);
    std::cout << "| vibrato, a triangle LFO | above Delay | 1.00-11.00 | " << centsText(1.0 - slope) << " / "
              << centsText(1.0 + slope) << " | " << centsText(fLo / 1000.0) << " / " << centsText(fHi / 1000.0)
              << " |\n";
}

// --- 5, 6: Dual and stereo ------------------------------------------------------------------------

/// The range of the peak level over 2 ms windows, in dB, and the lowest re
/// the input's peak.
std::pair<double, double> envelope(std::span<const float> y, std::size_t from, double inputPeak)
{
    double lo = 1e9;
    double hi = 0.0;
    for (std::size_t at = from; at + 96 <= y.size(); at += 96)
    {
        double e = 0.0;
        for (std::size_t i = at; i < at + 96; ++i)
        {
            e = std::max(e, static_cast<double>(std::fabs(y[i])));
        }
        lo = std::min(lo, e);
        hi = std::max(hi, e);
    }
    return {toDb(hi / lo), toDb(lo / inputPeak)};
}

double meanPowerDb(std::span<const float> y, std::span<const float> x, std::size_t from)
{
    double a = 0.0;
    double b = 0.0;
    for (std::size_t i = from; i < y.size(); ++i)
    {
        a += static_cast<double>(y[i]) * y[i];
        b += static_cast<double>(x[i]) * x[i];
    }
    return powerDb(a / b);
}

void reportDual()
{
    constexpr std::size_t n = std::size_t{4} * 48000;
    const auto sine = anoesis::test::sine(1000.0, rate, n, 0.5);
    std::vector<float> noise(n);
    anoesis::dsp::Random random{5};
    for (auto& v : noise)
    {
        v = 0.3f * random.nextBipolar();
    }
    std::vector<float> saw(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double p = std::fmod(110.0 * static_cast<double>(i) / static_cast<double>(rate), 1.0);
        saw[i] = static_cast<float>((2.0 * p) - 1.0) * 0.5f;
    }
    std::cout << "\n### 5. Dual Mode: the wet's level re the input, dB, and a 1 kHz sine's beating (the range of "
                 "its peak over 2 ms windows, and its lowest re the input), wet alone; Delay 10 ms, Depth 50%, "
                 "1 Hz\n\n"
                 "| Mode | white noise | 110 Hz saw | 1 kHz sine | the sine's beating | its lowest |\n"
                 "|---|---:|---:|---:|---:|---:|\n";
    for (const auto& [name, dual, sum] : {
             std::tuple{"one stage", false, ch::DualSum::half},
             std::tuple{"Dual, (a + b) / 2", true, ch::DualSum::half},
             std::tuple{"Dual, (a + b) / sqrt 2", true, ch::DualSum::rootHalf},
         })
    {
        const ch::Settings s{.dualSum = sum};
        const Knobs k{.delay = 10.0f, .depth = 0.5f, .rateHz = 1.0f, .dual = dual, .dryWet = 1.0f};
        const auto yNoise = monoProcess(s, k)(noise);
        const auto ySaw = monoProcess(s, k)(saw);
        const auto ySine = monoProcess(s, k)(sine);
        const auto [range, lowest] = envelope(ySine, 9600, 0.5);
        std::cout << "| " << name << " | " << fixed(meanPowerDb(yNoise, noise, 9600), 1) << " | "
                  << fixed(meanPowerDb(ySaw, saw, 9600), 1) << " | " << fixed(meanPowerDb(ySine, sine, 9600), 1)
                  << " | " << fixed(range, 1) << " | " << dbText(lowest) << " |\n";
    }
}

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
    constexpr std::size_t n = std::size_t{4} * 48000;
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
    const Knobs base{.delay = 10.0f, .depth = 0.5f, .rateHz = 1.0f, .dryWet = 0.5f};
    std::cout << "\n### 6. Stereo: the output's L/R correlation (white noise in; Delay 10 ms, Depth 50%, 1 Hz, "
                 "Dry/Wet 50%; then wet alone)\n\n"
                 "| Input | Phases | Mode | Width on | Width 0 | 50% | 100% | 100%, wet alone |\n"
                 "|---|---|---|---|---:|---:|---:|---:|\n";
    const auto row = [&](const char* input, const Buffer& x, ch::Phases phases, bool dual, ch::WidthPlace place)
    {
        std::cout << "| " << input << " | " << (phases == ch::Phases::opposite ? "L/R opposite" : "L/R quadrature")
                  << " | " << (dual ? "Dual" : "one stage") << " | "
                  << (place == ch::WidthPlace::wet ? "the wet" : "the output") << " |";
        for (const float w : {0.0f, 0.5f, 1.0f})
        {
            Knobs k = base;
            k.dual = dual;
            k.width = w;
            auto p = make({.phases = phases, .widthPlace = place}, k);
            std::cout << " " << fixed(correlation(renderStereo(p, x), 9600), 3) << " |";
        }
        Knobs k = base;
        k.dual = dual;
        k.dryWet = 1.0f;
        auto p = make({.phases = phases, .widthPlace = place}, k);
        std::cout << " " << fixed(correlation(renderStereo(p, x), 9600), 3) << " |\n";
    };
    for (const auto phases : {ch::Phases::opposite, ch::Phases::quadrature})
    {
        for (const bool dual : {false, true})
        {
            row("mono", mono, phases, dual, ch::WidthPlace::wet);
        }
    }
    for (const auto place : {ch::WidthPlace::wet, ch::WidthPlace::output})
    {
        row("stereo", wide, ch::Phases::opposite, false, place);
    }
}

// --- 7: feedback ----------------------------------------------------------------------------------

/// The chorus's own response, the round trip divided out.
std::vector<Complex> response(const ch::Settings& s, const Knobs& k)
{
    auto h = anoesis::test::impulseResponseSpectrum(monoProcess(s, k), responseSize);
    Knobs dry = k;
    dry.dryWet = 0.0f;
    const auto d = anoesis::test::impulseResponseSpectrum(monoProcess(s, dry), responseSize);
    for (std::size_t i = 0; i < h.size(); ++i)
    {
        h[i] /= d[i];
    }
    return h;
}

const char* compensationName(ch::Compensation c)
{
    switch (c)
    {
    case ch::Compensation::none:
        return "none";
    case ch::Compensation::peak:
        return "x (1 - k)";
    case ch::Compensation::power:
        return "x sqrt(1 - k^2)";
    }
    return "";
}

double binHz(std::size_t bin)
{
    return static_cast<double>(bin) * static_cast<double>(rate) / static_cast<double>(responseSize);
}

void reportFeedback()
{
    std::cout << "\n### 7. Feedback: the comb (Depth 0, Delay 2 ms, one stage). The wet alone: the first peak, the "
                 "highest peak and the mean power gain, 20 Hz-20 kHz; at Dry/Wet 50%: the deepest notch and the "
                 "mean power gain, dB\n\n"
                 "| Feedback | Sign | Compensation | first peak | wet: highest | wet: mean | 50%: deepest | "
                 "50%: mean |\n|---:|---|---|---:|---:|---:|---:|---:|\n";
    struct Row
    {
        float feedback;
        ch::FeedbackSign sign;
        ch::Compensation compensation;
    };
    const std::vector<Row> rows{
        {.feedback = 0.0f, .sign = ch::FeedbackSign::positive, .compensation = ch::Compensation::none},
        {.feedback = 0.5f, .sign = ch::FeedbackSign::positive, .compensation = ch::Compensation::none},
        {.feedback = 1.0f, .sign = ch::FeedbackSign::positive, .compensation = ch::Compensation::none},
        {.feedback = 1.0f, .sign = ch::FeedbackSign::positive, .compensation = ch::Compensation::peak},
        {.feedback = 1.0f, .sign = ch::FeedbackSign::positive, .compensation = ch::Compensation::power},
        {.feedback = 1.0f, .sign = ch::FeedbackSign::negative, .compensation = ch::Compensation::none},
    };
    for (const auto& row : rows)
    {
        const ch::Settings s{.feedbackSign = row.sign, .compensation = row.compensation};
        const auto wet = response(s, {.delay = 2.0f, .depth = 0.0f, .feedback = row.feedback, .dryWet = 1.0f});
        const auto half = response(s, {.delay = 2.0f, .depth = 0.0f, .feedback = row.feedback, .dryWet = 0.5f});
        double top = 0.0;
        double first = 0.0;
        double wetPower = 0.0;
        double deepest = std::numeric_limits<double>::infinity();
        double halfPower = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 1; binHz(i) < 20000.0; ++i)
        {
            if (binHz(i) < 20.0)
            {
                continue;
            }
            const double m = std::abs(wet[i]);
            if (first <= 0.0 && m > std::abs(wet[i - 1]) && m >= std::abs(wet[i + 1]) && m > 1.01)
            {
                first = binHz(i);
            }
            top = std::max(top, m);
            wetPower += m * m;
            deepest = std::min(deepest, std::abs(half[i]));
            halfPower += std::norm(half[i]);
            ++count;
        }
        const auto n = static_cast<double>(count);
        std::cout << "| " << fixed(100.0 * row.feedback, 0) << "% | "
                  << (row.sign == ch::FeedbackSign::positive ? "+" : "-") << " | " << compensationName(row.compensation)
                  << " | " << (first > 0.0 ? fixed(first, 0) + " Hz" : std::string{"-"}) << " | " << fixed(toDb(top), 1)
                  << " | " << fixed(powerDb(wetPower / n), 1) << " | " << dbText(toDb(deepest)) << " | "
                  << fixed(powerDb(halfPower / n), 1) << " |\n";
    }
}

// --- 8, 9: steps and the switch -------------------------------------------------------------------

template <typename Before, typename Change>
Buffer renderAround(ch::Chorus& p, const std::vector<float>& x, std::size_t at, Before before, Change change)
{
    auto b = monoBuffer(x);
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

/// The click of a transition at `at` (the distortion report's measure).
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

void apply(ch::Chorus& q, const Knobs& a)
{
    q.setDelay(a.delay);
    q.setDepth(a.depth);
    q.setFeedback(a.feedback);
    q.setDual(a.dual);
    q.setWidth(a.width);
    q.setDryWet(a.dryWet);
}

double stepClick(const ch::Settings& s, const Knobs& before, const Knobs& after, const std::vector<float>& x,
                 std::size_t at)
{
    const auto none = [](ch::Chorus&) {};
    auto steadyBefore = make(s, before);
    const auto from = renderAround(steadyBefore, x, at, none, none);
    auto steadyAfter = make(s, after);
    const auto to = renderAround(steadyAfter, x, at, none, none);
    auto p = make(s, before);
    const auto y = renderAround(p, x, at, none, [&](ch::Chorus& q) { apply(q, after); });
    return transitionClickDb(y, from, to, at);
}

void reportSteps()
{
    constexpr std::size_t n = 24576;
    constexpr std::size_t at = 16384;
    const auto x = anoesis::test::sine(220.0, rate, n, 0.5);
    const Knobs base{.delay = 5.0f, .depth = 0.3f, .rateHz = 0.5f, .feedback = 0.3f, .dryWet = 0.5f};
    auto const with = [&](auto f)
    {
        Knobs k = base;
        f(k);
        return k;
    };
    struct Step
    {
        const char* name;
        Knobs after;
    };
    const std::vector<Step> steps{
        {.name = "Feedback 30 -> 90%", .after = with([](Knobs& k) { k.feedback = 0.9f; })},
        {.name = "Width 100 -> 0%", .after = with([](Knobs& k) { k.width = 0.0f; })},
        {.name = "Dry/Wet 50 -> 100%", .after = with([](Knobs& k) { k.dryWet = 1.0f; })},
    };
    std::cout << "\n### 8. A knob step at a sample: the click (energy above 1 kHz re a unit step, dB; a 220 Hz "
                 "sine at -6 dBFS; Delay 5 ms, Depth 30%, 0.5 Hz, Feedback 30%, Dry/Wet 50%)\n\n"
                 "| Step | stepped | 10 ms ramp |\n|---|---:|---:|\n";
    for (const auto& step : steps)
    {
        std::cout << "| " << step.name << " |";
        for (const float ramp : {0.0f, 0.01f})
        {
            std::cout << " " << dbText(stepClick({.rampSeconds = ramp}, base, step.after, x, at)) << " |";
        }
        std::cout << "\n";
    }

    std::cout << "\nDelay's and Depth's changes, which move the read position: the click, and in brackets the "
                 "read position's fastest speed re real time (1 stands still, above 1 runs backwards; Depth's at "
                 "the LFO's top)\n\n"
                 "| Step | stepped | 10 ms ramp | 50 ms ramp | 100 ms ramp | 10 ms crossfade of taps |\n"
                 "|---|---:|---:|---:|---:|---:|\n";
    struct Move
    {
        const char* name;
        Knobs after;
        double movedMs;
        bool delay;
    };
    const std::vector<Move> moves{
        {.name = "Delay 5 -> 20 ms", .after = with([](Knobs& k) { k.delay = 20.0f; }), .movedMs = 15.0, .delay = true},
        {.name = "Delay 5 -> 6 ms", .after = with([](Knobs& k) { k.delay = 6.0f; }), .movedMs = 1.0, .delay = true},
        {.name = "Delay 5 -> 40 ms", .after = with([](Knobs& k) { k.delay = 40.0f; }), .movedMs = 35.0, .delay = true},
        {.name = "Depth 30 -> 90%", .after = with([](Knobs& k) { k.depth = 0.9f; }), .movedMs = 6.0, .delay = false},
    };
    // Dual's fade (rampSeconds, the only knob moving), for comparison.
    {
        const auto dualOn = with([](Knobs& k) { k.dual = true; });
        std::cout << "| Dual off -> on (its fade) |";
        for (const float ramp : {0.0f, 0.01f, 0.05f, 0.1f})
        {
            std::cout << " " << dbText(stepClick({.lineRampSeconds = ramp}, base, dualOn, x, at)) << " |";
        }
        std::cout << " - |\n";
    }
    for (const auto& move : moves)
    {
        std::cout << "| " << move.name << " |";
        for (const float ramp : {0.0f, 0.01f, 0.05f, 0.1f})
        {
            std::cout << " " << dbText(stepClick({.lineRampSeconds = ramp}, base, move.after, x, at));
            if (ramp > 0.0f)
            {
                std::cout << " (" << fixed(move.movedMs * 0.001 / ramp, 2) << ")";
            }
            std::cout << " |";
        }
        if (move.delay)
        {
            std::cout << " " << dbText(stepClick({.delayChange = ch::DelayChange::crossfade}, base, move.after, x, at))
                      << " |\n";
        }
        else
        {
            std::cout << " - |\n";
        }
    }
}

void reportSwitch()
{
    constexpr std::size_t n = 24576;
    constexpr std::size_t at = 16384;
    const auto x = anoesis::test::sine(220.0, rate, n, 0.5);
    const auto none = [](ch::Chorus&) {};
    const auto off = [](ch::Chorus& p)
    {
        p.setEnabled(false);
    };
    const auto startOff = [](ch::Chorus& p)
    {
        p.setEnabledImmediately(false);
    };
    const auto on = [](ch::Chorus& p)
    {
        p.setEnabled(true);
    };
    const auto dry = monoBuffer(x);
    std::cout << "\n### 9. The switch at a sample: the click (energy above 1 kHz re a unit step, dB; a 220 Hz sine "
                 "at -6 dBFS; Delay 10 ms, Depth 50%, 1 Hz, Dry/Wet 50%), against a 50 ms crossfade to or from the "
                 "chorus running all along\n\n"
                 "| Feedback | Switching | Lines' input | on -> off | off -> on |\n|---:|---|---|---:|---:|\n";
    struct Way
    {
        const char* name;
        ch::Switching switching;
        bool fadeWrites;
    };
    for (const float fb : {0.0f, 0.9f})
    {
        for (const auto& way : {
                 Way{.name = "skip", .switching = ch::Switching::skip, .fadeWrites = false},
                 Way{.name = "10 ms crossfade", .switching = ch::Switching::crossfade, .fadeWrites = false},
                 Way{.name = "10 ms crossfade", .switching = ch::Switching::crossfade, .fadeWrites = true},
             })
        {
            const ch::Settings s{.switching = way.switching, .fadeWrites = way.fadeWrites};
            const Knobs k{.feedback = fb};
            auto steadyOn = make(s, k);
            const auto onOut = renderAround(steadyOn, x, at, none, none);
            auto down = make(s, k);
            const auto yDown = renderAround(down, x, at, none, off);
            auto up = make(s, k);
            const auto yUp = renderAround(up, x, at, startOff, on);
            std::cout << "| " << fixed(100.0 * fb, 0) << "% | " << way.name << " | "
                      << (way.fadeWrites ? "faded in" : "as it is") << " | "
                      << dbText(transitionClickDb(yDown, onOut, dry, at)) << " | "
                      << dbText(transitionClickDb(yUp, dry, onOut, at)) << " |\n";
        }
    }
}

// --- 10: silence ----------------------------------------------------------------------------------

void reportSilence()
{
    constexpr std::size_t tone = 4800;
    constexpr std::size_t seconds = 20;
    constexpr std::size_t n = tone + (seconds * 48000);
    std::vector<float> x(n, 0.0f);
    const auto s = anoesis::test::sine(220.0, rate, tone, 0.9);
    std::ranges::copy(s, x.begin());
    std::cout << "\n### 10. Silence: time from the input's end to -120 dB re the tone, and to exact zero out, ms, "
                 "and the subnormal outputs on the way (no FTZ; Depth 50%, 1 Hz, Dry/Wet 50%, Dual)\n\n"
                 "| Delay | Feedback | Writes flushed | 2x: -120 dB | 2x: zero | subnormals | 1x: zero | subnormals |\n"
                 "|---:|---:|---|---:|---:|---:|---:|---:|\n";
    const auto ms = [&](std::size_t last)
    {
        return last + 1 >= n ? " > " + std::to_string(seconds * 1000)
                             : " " + fixed(1000.0 * static_cast<double>(last + 1 - tone) / rate, 0);
    };
    for (const float delay : {1.0f, 40.0f})
    {
        for (const float fb : {0.0f, 0.5f, 1.0f})
        {
            for (const bool flush : {true, false})
            {
                if (fb <= 0.0f && !flush)
                {
                    continue;
                }
                std::cout << "| " << fixed(delay, 0) << " ms | " << fixed(100.0 * fb, 0) << "% | "
                          << (flush ? "yes" : "no") << " |";
                for (const auto f : {OversamplingFactor::two, OversamplingFactor::none})
                {
                    auto p = make({.factor = f, .flushWrites = flush},
                                  {.delay = delay, .depth = 0.5f, .feedback = fb, .dual = true});
                    const auto y = renderMono(p, x);
                    std::size_t last = 0;
                    std::size_t loud = 0;
                    std::size_t subnormals = 0;
                    for (std::size_t i = 0; i < n; ++i)
                    {
                        if (y[i] > 0.0f || y[i] < 0.0f)
                        {
                            last = i;
                            subnormals += std::fpclassify(y[i]) == FP_SUBNORMAL ? 1U : 0U;
                        }
                        loud = std::fabs(y[i]) > 0.9e-6f ? i : loud;
                    }
                    if (f == OversamplingFactor::two)
                    {
                        std::cout << ms(loud) << " |";
                    }
                    std::cout << ms(last) << " | " << subnormals << " |";
                }
                std::cout << "\n";
            }
        }
    }
}

} // namespace

TEST_CASE("Chorus report: the stage-1 candidates", "[.][chorus-report]")
{
    std::cout << "## Chorus report (M1.7 task 3, stage 1)\n";
    reportHalfSample();
    reportSweptInterpolation();
    reportLfoUpdate();
    reportDepthLaws();
    reportDual();
    reportStereo();
    reportFeedback();
    reportSteps();
    reportSwitch();
    reportSilence();
    SUCCEED();
}
