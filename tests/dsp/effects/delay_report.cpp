// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The delay report (M1.7 task 6, stage 1; docs/dsp/delay.md): measures the
// candidates in delay_candidates.hpp and prints the doc's tables.
//
//  1. The times: the synced values, whole samples, and the lines' memory.
//  2. The read: each echo's treble, whole samples against Hermite.
//  3. Feedback: echoes to -60 dB, and the wet's level, across the knob.
//  4. Ping-pong: the first echoes' times and sides, each routing and Spread.
//  5. The cuts: their laws, each echo's response, and the open High Cut.
//  6. Smear: each echo's length, peak and chirp, each smear and place.
//  7. A time change: the click, stepped, crossfaded or glided.
//  8. A knob step: the click, stepped or ramped.
//  9. Dry/Wet: the output's level on noise, each law.
// 10. The switch: the click at a toggle, skip against crossfade.
// 11. Silence: the time to -120 dB, to exact zero and to rest, by flush.
//
// Hidden from the default run; run it in an optimised build (about 30 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[delay-report]"
//
// CPU: the "[delay]" benchmarks (tools/bench.sh "[delay]").

#include "../filters/filter_control_support.hpp"
#include "delay_candidates.hpp"

#include <anoesis/dsp/control/note_value.hpp>
#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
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
#include <vector>

namespace dl = anoesis::test::delay;
using anoesis::dsp::NoteValue;
using anoesis::test::Buffer;

namespace
{

constexpr float rate = 48000.0f;
constexpr std::size_t hostBlock = 512;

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

double powerDb(double ratio)
{
    return ratio > 0.0 ? 10.0 * std::log10(ratio) : -std::numeric_limits<double>::infinity();
}

struct Knobs
{
    float leftSeconds = 0.25f;
    float rightSeconds = 0.25f;
    float feedback = 0.5f;
    bool pingPong = false;
    float spread = 1.0f;
    float width = 1.0f;
    float lowCut = 0.0f;
    float highCut = 0.0f;
    float smear = 0.0f;
    float dryWet = 1.0f;
};

dl::Delay make(const dl::Settings& settings, const Knobs& k, float sampleRate = rate)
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
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = hostBlock, .numChannels = 2});
    return p;
}

Buffer renderStereo(dl::Delay& p, Buffer b)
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

/// The wet's response to a click of `left` and `right`, `seconds` long.
Buffer impulseResponse(const dl::Settings& s, Knobs k, double seconds, float sampleRate = rate, float left = 1.0f,
                       float right = 1.0f)
{
    k.dryWet = 1.0f;
    auto p = make(s, k, sampleRate);
    Buffer b{2, static_cast<std::size_t>(seconds * sampleRate)};
    b.channel(0)[0] = left;
    b.channel(1)[0] = right;
    return renderStereo(p, std::move(b));
}

/// The amplitude of x[from, from + n) at `hz` (a DFT bin, unwindowed).
double amplitudeAt(std::span<const float> x, std::size_t from, std::size_t n, double hz, double sampleRate)
{
    std::complex<double> sum{0.0, 0.0};
    const double w = 2.0 * std::numbers::pi * hz / sampleRate;
    for (std::size_t i = 0; i < n && from + i < x.size(); ++i)
    {
        sum += static_cast<double>(x[from + i]) * std::polar(1.0, -w * static_cast<double>(i));
    }
    return std::abs(sum);
}

double energyIn(std::span<const float> x, std::size_t from, std::size_t n)
{
    double e = 0.0;
    for (std::size_t i = from; i < from + n && i < x.size(); ++i)
    {
        e += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    }
    return e;
}

/// An octave bandpass (RBJ, constant 0 dB peak, Q sqrt 2), in double.
std::vector<double> octaveBand(std::span<const float> x, double hz, double sampleRate)
{
    const double w = 2.0 * std::numbers::pi * hz / sampleRate;
    const double alpha = std::sin(w) / (2.0 * std::numbers::sqrt2);
    const double a0 = 1.0 + alpha;
    const double b0 = alpha / a0;
    const double b2 = -alpha / a0;
    const double a1 = -2.0 * std::cos(w) / a0;
    const double a2 = (1.0 - alpha) / a0;
    std::vector<double> y(x.size());
    double x1 = 0.0;
    double x2 = 0.0;
    double y1 = 0.0;
    double y2 = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        const double v = (b0 * x[i]) + (b2 * x2) - (a1 * y1) - (a2 * y2);
        x2 = x1;
        x1 = x[i];
        y2 = y1;
        y1 = v;
        y[i] = v;
    }
    return y;
}

const char* smearName(dl::SmearKind k)
{
    return k == dl::SmearKind::diffusion ? "diffusion" : "dispersion";
}

const char* slopeName(dl::FilterSlope s)
{
    switch (s)
    {
    case dl::FilterSlope::matchedOnePole:
        return "1-pole, matched";
    case dl::FilterSlope::onePole:
        return "1-pole, TPT";
    case dl::FilterSlope::twoPole:
        return "2-pole, TPT";
    }
    return "";
}

const char* placeName(dl::Place p)
{
    return p == dl::Place::inLoop ? "in the loop" : "on the wet";
}

// --- 1: the times -------------------------------------------------------------------------------------

/// The template's 16 values, shortest first: 1/64 to 1/2.
std::vector<NoteValue> templateValues()
{
    std::vector<NoteValue> v;
    for (const auto& n : anoesis::dsp::syncNoteValues)
    {
        const auto w = n.wholeNotes();
        if (w <= anoesis::dsp::Ratio{1, 2} && w >= anoesis::dsp::Ratio{1, 64})
        {
            v.push_back(n);
        }
    }
    std::ranges::reverse(v);
    return v;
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

void reportTimes()
{
    std::cout << "\n### 1. The times: the template's 16 synced values at 120 BPM, their length in samples at "
                 "44.1 kHz, and whole samples' error\n\n"
                 "| Value | ms at 120 BPM | samples at 44.1 kHz | whole samples' error, us | at 128 BPM, samples | "
                 "error, us |\n|---|---:|---:|---:|---:|---:|\n";
    for (const auto& n : templateValues())
    {
        const double s120 = anoesis::dsp::noteSamples(n, 120.0, 44100.0);
        const double s128 = anoesis::dsp::noteSamples(n, 128.0, 44100.0);
        const auto error = [](double s)
        {
            return 1e6 * std::fabs(std::round(s) - s) / 44100.0;
        };
        std::cout << "| " << noteName(n) << " | " << fixed(1000.0 * anoesis::dsp::noteSeconds(n, 120.0), 2) << " | "
                  << fixed(s120, 2) << " | " << fixed(error(s120), 1) << " | " << fixed(s128, 2) << " | "
                  << fixed(error(s128), 1) << " |\n";
    }

    std::cout << "\nThe longest value, 1/2, against the tempo, and one line's memory for the longest time "
                 "(a power of two, floats)\n\n"
                 "| Longest time | 1/2 reaches it down to | 44.1 kHz | 48 kHz | 96 kHz | 192 kHz |\n"
                 "|---|---:|---:|---:|---:|---:|\n";
    for (const double seconds : {2.0, 4.0, 6.0})
    {
        std::cout << "| " << fixed(seconds, 0) << " s | " << fixed(120.0 / seconds, 0) << " BPM |";
        for (const double r : {44100.0, 48000.0, 96000.0, 192000.0})
        {
            const auto samples = static_cast<std::size_t>(std::ceil(seconds * r)) + 4 + 4 + 1;
            const double mb = static_cast<double>(std::bit_ceil(samples)) * 4.0 / (1024.0 * 1024.0);
            std::cout << " " << fixed(mb, 1) << " MB |";
        }
        std::cout << "\n";
    }
}

// --- 2: the read -------------------------------------------------------------------------------------

void reportRead()
{
    // A time half a sample past a whole one, Hermite's worst fraction:
    // 5000.5 samples at 44.1 kHz.
    constexpr float r = 44100.0f;
    const float seconds = 5000.5f / r;
    std::cout << "\n### 2. The read: echo n's level at 5, 10 and 15 kHz re its level at 1 kHz, dB (44.1 kHz; "
                 "Delay 5000.5 samples, Hermite's worst fraction; Feedback 100%; the cuts at their open ends, "
                 "first-order TPT, so the read's loss stands out; Smear 0)\n\n"
                 "| Read | echo | 5 kHz | 10 kHz | 15 kHz |\n|---|---:|---:|---:|---:|\n";
    for (const auto read : {dl::TimeRead::wholeSamples, dl::TimeRead::fractional})
    {
        const auto ir = impulseResponse({.timeRead = read, .filterSlope = dl::FilterSlope::onePole},
                                        {.leftSeconds = seconds, .rightSeconds = seconds, .feedback = 1.0f}, 2.4, r);
        for (const std::size_t echo : {std::size_t{1}, std::size_t{5}, std::size_t{10}, std::size_t{20}})
        {
            const auto at = static_cast<std::size_t>(std::floor(5000.5 * static_cast<double>(echo))) - 32;
            const auto left = ir.channel(0);
            const double ref = amplitudeAt(left, at, 512, 1000.0, r);
            std::cout << "| " << (read == dl::TimeRead::wholeSamples ? "whole samples" : "Hermite") << " | " << echo
                      << " |";
            for (const double hz : {5000.0, 10000.0, 15000.0})
            {
                std::cout << " " << fixed(20.0 * std::log10(amplitudeAt(left, at, 512, hz, r) / ref), 2) << " |";
            }
            std::cout << "\n";
        }
    }
}

// --- 3: feedback -------------------------------------------------------------------------------------

void reportFeedback()
{
    std::cout << "\n### 3. Feedback: the echoes to -60 dB and their time at 1/4 at 120 BPM (500 ms), from the law; "
                 "then the wet's steady level on white noise, dB re the input (Delay 250 ms, the cuts open, "
                 "measured over 8-10 s)\n\n"
                 "| Top | Feedback | k | dB a pass | echoes to -60 dB | s at 1/4, 120 BPM | wet level |\n"
                 "|---:|---:|---:|---:|---:|---:|---:|\n";
    anoesis::dsp::Random random{11};
    const auto n = static_cast<std::size_t>(10.0f * rate);
    std::vector<float> noise(n);
    for (auto& v : noise)
    {
        v = 0.5f * random.nextBipolar();
    }
    const double inPower = energyIn(noise, std::size_t{8} * 48000, std::size_t{2} * 48000);
    for (const float top : {0.9f, 1.0f})
    {
        for (const float f : {0.25f, 0.5f, 0.75f, 1.0f})
        {
            const double k = static_cast<double>(top) * static_cast<double>(f);
            const double perPass = 20.0 * std::log10(k);
            const double echoes = perPass < 0.0 ? -60.0 / perPass : std::numeric_limits<double>::infinity();
            auto p = make({.maxFeedback = top}, {.feedback = f});
            const auto y = renderStereo(p, monoBuffer(noise));
            const double wet = energyIn(y.channel(0), std::size_t{8} * 48000, std::size_t{2} * 48000);
            std::cout << "| " << fixed(top, 1) << " | " << fixed(100.0 * f, 0) << "% | " << fixed(k, 3) << " | "
                      << fixed(perPass, 2) << " | " << (std::isfinite(echoes) ? fixed(echoes, 1) : "never") << " | "
                      << (std::isfinite(echoes) ? fixed(0.5 * echoes, 1) : "never") << " | "
                      << fixed(powerDb(wet / inPower), 1) << " |\n";
        }
    }
}

// --- 4: ping-pong ------------------------------------------------------------------------------------

std::string sideText(double l, double r)
{
    const double d = powerDb(l / r);
    if (!std::isfinite(d) || std::fabs(d) > 30.0)
    {
        return l > r ? "L" : "R";
    }
    if (std::fabs(d) < 0.5)
    {
        return "C";
    }
    return (d > 0.0 ? "L+" : "R+") + fixed(std::fabs(d), 0);
}

void reportPingPong()
{
    // Delay L 1/8 (250 ms), Delay R 1/8D (375 ms) at 120 BPM, Feedback 70%.
    constexpr double tl = 0.25;
    constexpr double tr = 0.375;
    std::cout << "\n### 4. Ping-pong: the first six echoes of a click, ms and side (L, R, C, or the louder side "
                 "and by how many dB), and the wet's energy re normal mode's (Delay L 1/8 = 250 ms, Delay R 1/8D "
                 "= 375 ms at 120 BPM, Feedback 70%, Width 100%)\n\n"
                 "| Routing | Spread | click | echoes | wet energy, dB |\n|---|---:|---|---|---:|\n";
    struct Way
    {
        const char* name;
        bool pingPong;
        dl::PingPongInput input;
    };
    std::vector<double> times;
    for (int a = 0; a < 6; ++a)
    {
        for (int b = 0; b < 6; ++b)
        {
            if (a + b > 0)
            {
                times.push_back((a * tl) + (b * tr));
            }
        }
    }
    std::ranges::sort(times);
    const auto [first, last] = std::ranges::unique(times, [](double x, double y) { return std::fabs(x - y) < 1e-9; });
    times.erase(first, last);
    double normalEnergy = 0.0;
    for (const auto& way : {
             Way{.name = "normal", .pingPong = false, .input = dl::PingPongInput::spreadInput},
             Way{.name = "Spread's input", .pingPong = true, .input = dl::PingPongInput::spreadInput},
             Way{.name = "output panning", .pingPong = true, .input = dl::PingPongInput::panOutput},
         })
    {
        for (const float spread : {0.0f, 0.5f, 1.0f})
        {
            if (!way.pingPong && spread < 1.0f)
            {
                continue;
            }
            for (const bool centred : {true, false})
            {
                const auto ir = impulseResponse({.pingPongInput = way.input},
                                                {
                                                    .leftSeconds = static_cast<float>(tl),
                                                    .rightSeconds = static_cast<float>(tr),
                                                    .feedback = 0.7f,
                                                    .pingPong = way.pingPong,
                                                    .spread = spread,
                                                },
                                                3.0, rate, 1.0f, centred ? 1.0f : 0.0f);
                const double total =
                    energyIn(ir.channel(0), 0, ir.numSamples()) + energyIn(ir.channel(1), 0, ir.numSamples());
                if (!way.pingPong && centred)
                {
                    normalEnergy = total;
                }
                double loudest = 0.0;
                for (const double t : times)
                {
                    const auto at = static_cast<std::size_t>(std::lround(t * rate));
                    loudest =
                        std::max(loudest, energyIn(ir.channel(0), at - 8, 72) + energyIn(ir.channel(1), at - 8, 72));
                }
                std::string echoes;
                int count = 0;
                for (const double t : times)
                {
                    const auto at = static_cast<std::size_t>(std::lround(t * rate));
                    const double l = energyIn(ir.channel(0), at - 8, 72);
                    const double r = energyIn(ir.channel(1), at - 8, 72);
                    if (l + r < 1e-4 * loudest || count == 6)
                    {
                        continue;
                    }
                    echoes += (count > 0 ? ", " : "") + fixed(1000.0 * t, 0) + " " + sideText(l, r);
                    ++count;
                }
                std::cout << "| " << way.name << " | " << (way.pingPong ? fixed(100.0 * spread, 0) + "%" : "-") << " | "
                          << (centred ? "centred" : "left") << " | " << echoes << " | "
                          << (centred ? fixed(powerDb(total / normalEnergy), 1) : "") << " |\n";
            }
        }
    }
}

// --- 5: the cuts -------------------------------------------------------------------------------------

void reportCuts()
{
    std::cout << "\n### 5. The cuts: the laws (Hz), from the template's converter\n\n"
                 "| Knob | 0 | 2.5 | 5 | 7.5 | 10 |\n|---|---:|---:|---:|---:|---:|\n";
    std::cout << "| Low Cut |";
    for (const float v : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
    {
        std::cout << " " << fixed(dl::lowCutHzFor(v), 1) << " |";
    }
    std::cout << "\n| High Cut |";
    for (const float v : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
    {
        std::cout << " " << fixed(dl::highCutHzFor(v), 1) << " |";
    }
    std::cout << "\n";

    std::cout << "\nEcho n's gain re k^(n-1), dB: Low Cut 5 (292 Hz), High Cut 5 (1.32 kHz), Delay 250 ms, "
                 "Feedback 50%, Smear 0\n\n"
                 "| Slope | Place | echo | 100 Hz | 292 Hz | 700 Hz | 1.32 kHz | 5 kHz |\n"
                 "|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto slope : {dl::FilterSlope::matchedOnePole, dl::FilterSlope::onePole, dl::FilterSlope::twoPole})
    {
        for (const auto place : {dl::Place::inLoop, dl::Place::onWet})
        {
            const auto ir = impulseResponse({.place = place, .filterSlope = slope},
                                            {.feedback = 0.5f, .lowCut = 0.5f, .highCut = 0.5f}, 1.3);
            for (const std::size_t echo : {std::size_t{1}, std::size_t{4}})
            {
                const std::size_t at = (echo * 12000) - 64;
                const double k = std::pow(0.45, static_cast<double>(echo - 1));
                std::cout << "| " << slopeName(slope) << " | " << placeName(place) << " | " << echo << " |";
                for (const double hz : {100.0, 292.0, 700.0, 1320.0, 5000.0})
                {
                    std::cout << " " << fixed(20.0 * std::log10(amplitudeAt(ir.channel(0), at, 8192, hz, rate) / k), 1)
                              << " |";
                }
                std::cout << "\n";
            }
        }
    }

    std::cout << "\nThe open High Cut (21.12 kHz): its loss a pass and over 20 passes at three rates, dB, measured "
                 "(a click through the cuts alone, Low Cut 0), against the analog one-pole's\n\n"
                 "| Design | Rate | 10 kHz | 15 kHz | 20 kHz | 10 kHz x 20 | 15 kHz x 20 |\n"
                 "|---|---|---:|---:|---:|---:|---:|\n";
    for (const auto slope : {dl::FilterSlope::onePole, dl::FilterSlope::matchedOnePole})
    {
        for (const float r : {44100.0f, 48000.0f, 96000.0f})
        {
            const auto c = dl::cutCoefficientsFor(0.0f, 0.0f, r, slope);
            dl::Cuts cuts;
            std::vector<float> h(4096, 0.0f);
            for (std::size_t i = 0; i < h.size(); ++i)
            {
                h[i] = cuts.process(i == 0 ? 1.0f : 0.0f, c, slope, 0.0f);
            }
            const auto db = [&](double hz)
            {
                return 20.0 * std::log10(amplitudeAt(h, 0, h.size(), hz, r));
            };
            std::cout << "| " << slopeName(slope) << " | " << fixed(r / 1000.0f, 1) << " kHz |";
            for (const double hz : {10000.0, 15000.0, 20000.0})
            {
                std::cout << " " << fixed(db(hz), 2) << " |";
            }
            for (const double hz : {10000.0, 15000.0})
            {
                std::cout << " " << fixed(20.0 * db(hz), 1) << " |";
            }
            std::cout << "\n";
        }
    }
    std::cout << "| analog | - |";
    for (const double hz : {10000.0, 15000.0, 20000.0})
    {
        const double t = hz / static_cast<double>(dl::highCutMaxHz);
        std::cout << " " << fixed(-10.0 * std::log10(1.0 + (t * t)), 2) << " |";
    }
    for (const double hz : {10000.0, 15000.0})
    {
        const double t = hz / static_cast<double>(dl::highCutMaxHz);
        std::cout << " " << fixed(-200.0 * std::log10(1.0 + (t * t)), 1) << " |";
    }
    std::cout << "\n";

    std::cout << "\nHigh Cut 5 (1.32 kHz) and 7.5 (330 Hz) at three rates, the response at the cutoff and an octave "
                 "above, dB (a click through the cuts alone, Low Cut 0)\n\n"
                 "| Design | High Cut | 44.1 kHz: fc | 2 fc | 96 kHz: fc | 2 fc |\n|---|---:|---:|---:|---:|---:|\n";
    for (const auto slope : {dl::FilterSlope::onePole, dl::FilterSlope::matchedOnePole})
    {
        for (const float v : {0.5f, 0.75f})
        {
            std::cout << "| " << slopeName(slope) << " | " << fixed(10.0 * v, 1) << " |";
            for (const float r : {44100.0f, 96000.0f})
            {
                const auto c = dl::cutCoefficientsFor(0.0f, v, r, slope);
                dl::Cuts cuts;
                std::vector<float> h(16384, 0.0f);
                for (std::size_t i = 0; i < h.size(); ++i)
                {
                    h[i] = cuts.process(i == 0 ? 1.0f : 0.0f, c, slope, 0.0f);
                }
                const double fc = dl::highCutHzFor(v);
                for (const double hz : {fc, 2.0 * fc})
                {
                    std::cout << " " << fixed(20.0 * std::log10(amplitudeAt(h, 0, h.size(), hz, r)), 2) << " |";
                }
            }
            std::cout << "\n";
        }
    }
}

// --- 6: smear ------------------------------------------------------------------------------------------

/// The span holding the middle 90% of x[from, from + n)'s energy, in samples,
/// and its peak.
std::pair<double, double> spreadAndPeak(std::span<const float> x, std::size_t from, std::size_t n)
{
    const double total = energyIn(x, from, n);
    double sum = 0.0;
    std::size_t lo = from;
    std::size_t hi = from;
    for (std::size_t i = from; i < from + n; ++i)
    {
        sum += static_cast<double>(x[i]) * static_cast<double>(x[i]);
        if (sum < 0.05 * total)
        {
            lo = i;
        }
        if (sum < 0.95 * total)
        {
            hi = i;
        }
    }
    double peak = 0.0;
    for (std::size_t i = from; i < from + n; ++i)
    {
        peak = std::max(peak, std::fabs(static_cast<double>(x[i])));
    }
    return {static_cast<double>(hi - lo), peak};
}

/// The energy centroid of a band of x over [from, from + n), in samples.
double bandCentroid(std::span<const float> x, std::size_t from, std::size_t n, double hz)
{
    const auto y = octaveBand(x, hz, rate);
    double e = 0.0;
    double t = 0.0;
    for (std::size_t i = from; i < from + n; ++i)
    {
        const double v = y[i] * y[i];
        e += v;
        t += v * static_cast<double>(i - from);
    }
    return t / e;
}

void reportSmear()
{
    std::cout << "\n### 6. Smear: echo n's length (the span of the middle 90% of its energy, ms), its peak re the "
                 "unsmeared echo's at the same place (dB; the energy is the same, so a lower peak is a softer "
                 "attack), and how much later its 250 Hz band arrives than its 4 kHz band, re the unsmeared echo "
                 "(ms; the bands' own filters put 0.85 ms between them) (a click; Delay 250 ms, Feedback 50%, the "
                 "cuts open)\n\n"
                 "| Smear | Place | Smear | echo 1: ms | peak | 250 Hz - 4 kHz | echo 5: ms | peak | "
                 "250 Hz - 4 kHz |\n|---|---|---:|---:|---:|---:|---:|---:|---:|\n";
    struct Plain
    {
        std::array<double, 2> peak{};
        std::array<double, 2> chirp{};
    };
    const auto plainAt = [&](dl::Place place)
    {
        const auto ir = impulseResponse({.place = place}, {.feedback = 0.5f}, 1.3);
        Plain plain;
        for (std::size_t k = 0; k < 2; ++k)
        {
            const std::size_t from = ((k == 0 ? 1 : 5) * 12000) - 600;
            plain.peak[k] = spreadAndPeak(ir.channel(0), from, 9000).second;
            plain.chirp[k] =
                bandCentroid(ir.channel(0), from, 9000, 250.0) - bandCentroid(ir.channel(0), from, 9000, 4000.0);
        }
        return plain;
    };
    const std::array<Plain, 2> plains{plainAt(dl::Place::inLoop), plainAt(dl::Place::onWet)};
    for (const auto kind : {dl::SmearKind::diffusion, dl::SmearKind::dispersion})
    {
        for (const auto place : {dl::Place::inLoop, dl::Place::onWet})
        {
            for (const float smear : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
            {
                if (smear <= 0.0f && (kind != dl::SmearKind::diffusion || place != dl::Place::inLoop))
                {
                    continue;
                }
                const auto ir =
                    impulseResponse({.place = place, .smearKind = kind}, {.feedback = 0.5f, .smear = smear}, 1.3);
                std::cout << "| " << (smear > 0.0f ? smearName(kind) : "none") << " | "
                          << (smear > 0.0f ? placeName(place) : "-") << " | " << fixed(10.0 * smear, 1) << " |";
                for (std::size_t k = 0; k < 2; ++k)
                {
                    const std::size_t echo = k == 0 ? 1 : 5;
                    const std::size_t from = (echo * 12000) - 600;
                    const auto [span, peak] = spreadAndPeak(ir.channel(0), from, 9000);
                    const double chirp = bandCentroid(ir.channel(0), from, 9000, 250.0) -
                                         bandCentroid(ir.channel(0), from, 9000, 4000.0);
                    const auto& plain = plains[place == dl::Place::inLoop ? 0 : 1];
                    std::cout << " " << fixed(1000.0 * span / rate, 1) << " | "
                              << fixed(20.0 * std::log10(peak / plain.peak[k]), 1) << " | "
                              << fixed(1000.0 * (chirp - plain.chirp[k]) / rate, 2) << " |";
                }
                std::cout << "\n";
            }
        }
    }
}

// --- 7, 8: changes ---------------------------------------------------------------------------------------

template <typename Before, typename Change>
Buffer renderAround(dl::Delay& p, const std::vector<float>& x, std::size_t at, Before before, Change change)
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

/// The click of a transition at `at` (the other effects' measure): the energy
/// above 1 kHz, re a unit step's, of the render less a 50 ms crossfade
/// between the steady outputs before and after.
double transitionClickDb(const Buffer& y, const Buffer& from, const Buffer& to, std::size_t at, std::size_t heard = 0)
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
        e += fc::energyAbove1k(err, (heard > 0 ? heard : at) + 32, rate) / (2.0 * unit);
    }
    return e > 0.0 ? 10.0 * std::log10(e) : -std::numeric_limits<double>::infinity();
}

/// A 220 Hz sine at -6 dBFS faded in over 50 ms, so its onset leaves no
/// broadband tail.
std::vector<float> softSine(std::size_t n)
{
    auto x = anoesis::test::sine(220.0, rate, n, 0.5);
    const auto fade = static_cast<std::size_t>(0.05 * rate);
    for (std::size_t i = 0; i < fade; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(fade);
        x[i] *= static_cast<float>(0.5 - (0.5 * std::cos(std::numbers::pi * t)));
    }
    return x;
}

void apply(dl::Delay& q, const Knobs& a)
{
    q.setTimes(a.leftSeconds, a.rightSeconds);
    q.setFeedback(a.feedback);
    q.setPingPong(a.pingPong);
    q.setSpread(a.spread);
    q.setWidth(a.width);
    q.setLowCut(a.lowCut);
    q.setHighCut(a.highCut);
    q.setSmear(a.smear);
    q.setDryWet(a.dryWet);
}

/// The click of a change at `at`, measured where it is heard (`heard`, or at
/// `at`): a change to what is written into the lines is heard a delay later.
double stepClick(const dl::Settings& s, const Knobs& before, const Knobs& after, const std::vector<float>& x,
                 std::size_t at, std::size_t heard = 0)
{
    const auto none = [](dl::Delay&) {};
    auto steadyBefore = make(s, before);
    const auto from = renderAround(steadyBefore, x, at, none, none);
    auto steadyAfter = make(s, after);
    const auto to = renderAround(steadyAfter, x, at, none, none);
    auto p = make(s, before);
    const auto y = renderAround(p, x, at, none, [&](dl::Delay& q) { apply(q, after); });
    return transitionClickDb(y, from, to, at, heard);
}

void reportTimeChanges()
{
    const auto n = static_cast<std::size_t>(2.2 * rate);
    const auto at = static_cast<std::size_t>(1.6 * rate);
    const auto x = softSine(n);
    const Knobs base{.leftSeconds = 0.25f, .rightSeconds = 0.25f, .feedback = 0.5f, .dryWet = 0.5f};
    std::cout << "\n### 7. A time change at a sample: the click (energy above 1 kHz re a unit step, dB; a 220 Hz sine "
                 "at -6 dBFS faded in, the change at 1.6 s; Feedback 50%, Dry/Wet 50%), and for a glide the read's "
                 "speed re real time while it moves (1 plays at pitch, below 0 runs backwards)\n\n"
                 "| Change | stepped | crossfade: 10 ms | 20 ms | 50 ms | 100 ms | glide: 100 ms | 500 ms |\n"
                 "|---|---:|---:|---:|---:|---:|---:|---:|\n";
    struct Move
    {
        const char* name;
        float toSeconds;
    };
    for (const auto& move : {
             Move{.name = "1/8 -> 1/8D (250 -> 375 ms)", .toSeconds = 0.375f},
             Move{.name = "250 -> 260 ms", .toSeconds = 0.26f},
             Move{.name = "1/8 -> 1/8T (250 -> 166.7 ms)", .toSeconds = 0.5f / 3.0f},
         })
    {
        Knobs after = base;
        after.leftSeconds = move.toSeconds;
        after.rightSeconds = move.toSeconds;
        const double moved = static_cast<double>(move.toSeconds) - 0.25;
        std::cout << "| " << move.name << " | "
                  << dbText(stepClick({.timeChange = dl::TimeChange::step}, base, after, x, at)) << " |";
        for (const float fade : {0.01f, 0.02f, 0.05f, 0.1f})
        {
            std::cout << " "
                      << dbText(stepClick({.timeChange = dl::TimeChange::crossfade, .timeFadeSeconds = fade}, base,
                                          after, x, at))
                      << " |";
        }
        for (const float ramp : {0.1f, 0.5f})
        {
            std::cout << " "
                      << dbText(stepClick({.timeChange = dl::TimeChange::ramp, .timeRampSeconds = ramp}, base, after, x,
                                          at))
                      << " (" << fixed(1.0 - (moved / static_cast<double>(ramp)), 2) << ") |";
        }
        std::cout << "\n";
    }
}

void reportSteps()
{
    const auto n = static_cast<std::size_t>(2.2 * rate);
    const auto at = static_cast<std::size_t>(1.6 * rate);
    const auto x = softSine(n);
    const Knobs base{.leftSeconds = 0.25f, .rightSeconds = 0.25f, .feedback = 0.5f, .dryWet = 0.5f};
    auto const with = [&](auto f)
    {
        Knobs k = base;
        f(k);
        return k;
    };
    struct Step
    {
        const char* name;
        Knobs before;
        Knobs after;
        bool written; ///< changes only what is written: heard a delay later
    };
    const Knobs pp = with([](Knobs& k) { k.pingPong = true; });
    const std::vector<Step> steps{
        {
            .name = "Feedback 50 -> 90%",
            .before = base,
            .after = with([](Knobs& k) { k.feedback = 0.9f; }),
            .written = true,
        },
        {.name = "PingPong off -> on", .before = base, .after = pp, .written = true},
        {
            .name = "Spread 100 -> 0% (ping-pong)",
            .before = pp,
            .after = with(
                [](Knobs& k)
                {
                    k.pingPong = true;
                    k.spread = 0.0f;
                }),
            .written = true,
        },
        {
            .name = "Width 100 -> 0% (ping-pong)",
            .before = pp,
            .after = with(
                [](Knobs& k)
                {
                    k.pingPong = true;
                    k.width = 0.0f;
                }),
            .written = false,
        },
        {.name = "Low Cut 0 -> 5", .before = base, .after = with([](Knobs& k) { k.lowCut = 0.5f; }), .written = false},
        {
            .name = "High Cut 0 -> 5",
            .before = base,
            .after = with([](Knobs& k) { k.highCut = 0.5f; }),
            .written = false,
        },
        {
            .name = "Dry/Wet 50 -> 100%",
            .before = base,
            .after = with([](Knobs& k) { k.dryWet = 1.0f; }),
            .written = false,
        },
    };
    const auto delayed = at + static_cast<std::size_t>(0.25f * rate);
    std::cout << "\n### 8. A knob step at a sample: the click (as table 7; Delay 250 ms, Feedback 50%, Dry/Wet 50%), "
                 "measured where it is heard: at the step, or 250 ms later for a knob that changes only what is "
                 "written into the lines (*)\n\n"
                 "| Step | stepped | 10 ms ramp, coefficients on the 32-sample grid | 10 ms ramp, coefficients every "
                 "host sample |\n|---|---:|---:|---:|\n";
    for (const auto& step : steps)
    {
        const std::size_t heard = step.written ? delayed : 0;
        std::cout << "| " << step.name << (step.written ? " (*)" : "") << " | "
                  << dbText(stepClick({.rampSeconds = 0.0f}, step.before, step.after, x, at, heard)) << " | "
                  << dbText(stepClick({.coefficientUpdate = dl::CoefficientUpdate::grid}, step.before, step.after, x,
                                      at, heard))
                  << " | "
                  << dbText(stepClick({.coefficientUpdate = dl::CoefficientUpdate::hostSample}, step.before, step.after,
                                      x, at, heard))
                  << " |\n";
    }

    std::cout << "\nSmear's changes: the click with Smear's ramp of each length, its coefficients every host sample "
                 "(Smear 0 -> 10 and 3 -> 7, in the loop)\n\n"
                 "| Smear | Step | stepped | 10 ms | 50 ms | 100 ms | 200 ms | 10 ms on the grid |\n"
                 "|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto kind : {dl::SmearKind::diffusion, dl::SmearKind::dispersion})
    {
        for (const auto& [from, to] : {std::pair{0.0f, 1.0f}, std::pair{0.3f, 0.7f}})
        {
            const auto b = with([&](Knobs& k) { k.smear = from; });
            const auto a = with([&](Knobs& k) { k.smear = to; });
            std::cout << "| " << smearName(kind) << " | " << fixed(10.0 * from, 0) << " -> " << fixed(10.0 * to, 0)
                      << " |";
            for (const float ramp : {0.0f, 0.01f, 0.05f, 0.1f, 0.2f})
            {
                std::cout << " " << dbText(stepClick({.smearKind = kind, .smearRampSeconds = ramp}, b, a, x, at))
                          << " |";
            }
            std::cout << " "
                      << dbText(stepClick(
                             {
                                 .smearKind = kind,
                                 .coefficientUpdate = dl::CoefficientUpdate::grid,
                                 .smearRampSeconds = 0.01f,
                             },
                             b, a, x, at))
                      << " |\n";
        }
    }
}

// --- 9: Dry/Wet ------------------------------------------------------------------------------------------

void reportMix()
{
    std::cout << "\n### 9. Dry/Wet: the output's power on white noise, dB re the input (Delay 250 ms, the cuts open, "
                 "measured over 2-4 s)\n\n"
                 "| Law | Feedback | 25% | 50% | 75% | 100% (the wet) |\n|---|---:|---:|---:|---:|---:|\n";
    anoesis::dsp::Random random{21};
    const auto n = static_cast<std::size_t>(4.0f * rate);
    std::vector<float> noise(n);
    for (auto& v : noise)
    {
        v = 0.5f * random.nextBipolar();
    }
    const double inPower = energyIn(noise, std::size_t{2} * 48000, std::size_t{2} * 48000);
    for (const auto law : {dl::MixLaw::linear, dl::MixLaw::equalPower})
    {
        for (const float f : {0.0f, 0.5f})
        {
            std::cout << "| " << (law == dl::MixLaw::linear ? "linear" : "equal power") << " | " << fixed(100.0 * f, 0)
                      << "% |";
            for (const float w : {0.25f, 0.5f, 0.75f, 1.0f})
            {
                auto p = make({.mixLaw = law}, {.feedback = f, .dryWet = w});
                const auto y = renderStereo(p, monoBuffer(noise));
                std::cout << " "
                          << fixed(powerDb(energyIn(y.channel(0), std::size_t{2} * 48000, std::size_t{2} * 48000) /
                                           inPower),
                                   1)
                          << " |";
            }
            std::cout << "\n";
        }
    }
}

// --- 10: the switch --------------------------------------------------------------------------------------

void reportSwitch()
{
    const auto n = static_cast<std::size_t>(2.2 * rate);
    const auto at = static_cast<std::size_t>(1.6 * rate);
    const auto x = softSine(n);
    const auto none = [](dl::Delay&) {};
    const auto off = [](dl::Delay& p)
    {
        p.setEnabled(false);
    };
    const auto startOff = [](dl::Delay& p)
    {
        p.setEnabledImmediately(false);
    };
    const auto on = [](dl::Delay& p)
    {
        p.setEnabled(true);
    };
    const auto dry = monoBuffer(x);
    std::cout << "\n### 10. The switch at a sample: the click (as table 7; Delay 250 ms, Feedback 50%, Dry/Wet 50%), "
                 "against a 50 ms crossfade to or from the delay running all along\n\n"
                 "| Switching | The lines' input | on -> off | off -> on |\n|---|---|---:|---:|\n";
    struct Way
    {
        const char* name;
        dl::Switching switching;
        bool fadeWrites;
    };
    for (const auto& way : {
             Way{.name = "skip", .switching = dl::Switching::skip, .fadeWrites = false},
             Way{.name = "10 ms crossfade", .switching = dl::Switching::crossfade, .fadeWrites = false},
             Way{.name = "10 ms crossfade", .switching = dl::Switching::crossfade, .fadeWrites = true},
         })
    {
        const dl::Settings s{.switching = way.switching, .fadeWrites = way.fadeWrites};
        const Knobs k{.feedback = 0.5f, .dryWet = 0.5f};
        auto steadyOn = make(s, k);
        const auto onOut = renderAround(steadyOn, x, at, none, none);
        auto down = make(s, k);
        const auto yDown = renderAround(down, x, at, none, off);
        auto up = make(s, k);
        const auto yUp = renderAround(up, x, at, startOff, on);
        std::cout << "| " << way.name << " | " << (way.fadeWrites ? "faded in" : "as it is") << " | "
                  << dbText(transitionClickDb(yDown, onOut, dry, at)) << " | "
                  << dbText(transitionClickDb(yUp, dry, onOut, at)) << " |\n";
    }
}

// --- 11: silence -----------------------------------------------------------------------------------------

void reportSilence()
{
    constexpr std::size_t tone = 4800;
    std::cout << "\n### 11. Silence: the time from a 100 ms tone's end (300 Hz at -1 dBFS) to -120 dB re the tone, to "
                 "exact zero out, and to rest (every line, filter and smear state 0), s, and the subnormal outputs "
                 "on the way (no FTZ; Delay 250 ms, Smear 3, Dry/Wet 50%, the cuts open)\n\n"
                 "| Top | Feedback | Flushed below | -120 dB | exact zero | at rest | subnormal outputs |\n"
                 "|---:|---:|---|---:|---:|---:|---:|\n";
    struct Case
    {
        float top;
        float feedback;
        double seconds;
    };
    for (const auto& c : {
             Case{.top = 0.9f, .feedback = 0.5f, .seconds = 30.0},
             Case{.top = 0.9f, .feedback = 1.0f, .seconds = 240.0},
             Case{.top = 1.0f, .feedback = 1.0f, .seconds = 60.0},
         })
    {
        struct Flush
        {
            const char* name;
            float below;
        };
        for (const auto& flush : {
                 Flush{.name = "FLT_MIN", .below = std::numeric_limits<float>::min()},
                 Flush{.name = "2^-30 (-181 dB)", .below = 0x1p-30f},
                 Flush{.name = "never", .below = 0.0f},
             })
        {
            const auto n = static_cast<std::size_t>(c.seconds * rate) + tone;
            auto p = make({.maxFeedback = c.top, .flushBelow = flush.below},
                          {.feedback = c.feedback, .smear = 0.3f, .dryWet = 0.5f});
            Buffer b{2, hostBlock};
            const auto s = anoesis::test::sine(300.0, rate, tone, 0.9);
            std::size_t last = 0;
            std::size_t loud = 0;
            std::size_t rest = 0;
            std::size_t subnormals = 0;
            for (std::size_t from = 0; from < n; from += hostBlock)
            {
                for (std::size_t i = 0; i < hostBlock; ++i)
                {
                    const float v = from + i < tone ? s[from + i] : 0.0f;
                    b.channel(0)[i] = v;
                    b.channel(1)[i] = v;
                }
                p.process(b.block());
                for (std::size_t i = 0; i < hostBlock && from + i >= tone; ++i)
                {
                    for (std::size_t ch = 0; ch < 2; ++ch)
                    {
                        const float v = b.channel(ch)[i];
                        if (v > 0.0f || v < 0.0f)
                        {
                            last = from + i;
                            subnormals += std::fpclassify(v) == FP_SUBNORMAL ? 1U : 0U;
                        }
                        loud = std::fabs(v) > 0.9e-6f ? from + i : loud;
                    }
                }
                if (rest == 0 && from + hostBlock > tone && p.isAtRest())
                {
                    rest = from + hostBlock;
                }
            }
            const auto text = [&](std::size_t i)
            {
                return i + hostBlock >= n ? "> " + fixed(c.seconds, 0)
                                          : fixed(static_cast<double>(i + 1 - tone) / rate, 2);
            };
            std::cout << "| " << fixed(c.top, 1) << " | " << fixed(100.0 * c.feedback, 0) << "% | " << flush.name
                      << " | " << text(loud) << " | " << text(last) << " | "
                      << (rest == 0 ? "> " + fixed(c.seconds, 0) : text(rest)) << " | " << subnormals << " |\n";
        }
    }
}

} // namespace

TEST_CASE("Delay report: the stage-1 candidates", "[.][delay-report]")
{
    std::cout << "\n## The delay's stage-1 candidates (docs/dsp/delay.md)\n";
    reportTimes();
    reportRead();
    reportFeedback();
    reportPingPong();
    reportCuts();
    reportSmear();
    reportTimeChanges();
    reportSteps();
    reportMix();
    reportSwitch();
    reportSilence();
    SUCCEED();
}
