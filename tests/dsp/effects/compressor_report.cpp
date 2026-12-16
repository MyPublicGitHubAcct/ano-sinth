// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The compressor report (M1.7 task 7, stage 1; docs/dsp/compressor.md):
// measures the candidates in compressor_candidates.hpp and prints the doc's
// tables.
//
//  1. The laws: Ratio, Attack and Release across the knob.
//  2. The static curve: the output's peak against the input's level.
//  3. The times: attack and release measured, per ballistics and level.
//  4. Distortion: THD at fast settings, and aliasing at 1x and 2x.
//  5. Transients: a drum hit's peak over the curve, lookahead or not.
//  6. Stereo: a quiet centred sound's image under a loud left one.
//  7. Level and make-up: a saw and a pluck with echoes, each make-up.
//  8. A knob step: the click, stepped or ramped.
//  9. The switch: the click at a toggle, skip against crossfade.
// 10. Silence: the time to rest and the subnormal states, by flush.
// 11. After the delay: the delay's wet through the compressor.
//
// Hidden from the default run; run it in an optimised build (about 3 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[compressor-report]"
//
// CPU: the "[compressor]" benchmarks (tools/bench.sh "[compressor]").

#include "../filters/filter_control_support.hpp"
#include "compressor_candidates.hpp"
#include "delay_candidates.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/measure.hpp>
#include <anoesis/test/signals.hpp>
#include <anoesis/test/window.hpp>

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

namespace cp = anoesis::test::compressor;
using anoesis::dsp::OversamplingFactor;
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

double db(double amplitude)
{
    return amplitude > 0.0 ? 20.0 * std::log10(amplitude) : -std::numeric_limits<double>::infinity();
}

struct Knobs
{
    float thresholdDb = -20.0f;
    float ratio = 100.0f;
    float attackSeconds = 0.001f;
    float releaseSeconds = 0.1f;
};

cp::Compressor make(const cp::Settings& s, const Knobs& k, float sampleRate = rate)
{
    cp::Compressor p{s};
    p.setThresholdDbImmediately(k.thresholdDb);
    p.setRatioImmediately(k.ratio);
    p.setAttackSeconds(k.attackSeconds);
    p.setReleaseSeconds(k.releaseSeconds);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = hostBlock, .numChannels = 2});
    return p;
}

Buffer monoBuffer(std::span<const float> x)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    return b;
}

Buffer renderStereo(cp::Compressor& p, Buffer b)
{
    anoesis::dsp::processInChunks(p, b.block(), hostBlock);
    return b;
}

double peakIn(std::span<const float> x, std::size_t from, std::size_t to)
{
    double p = 0.0;
    for (std::size_t i = from; i < to && i < x.size(); ++i)
    {
        p = std::max(p, static_cast<double>(std::fabs(x[i])));
    }
    return p;
}

double rmsIn(std::span<const float> x, std::size_t from, std::size_t to)
{
    double e = 0.0;
    for (std::size_t i = from; i < to; ++i)
    {
        e += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    }
    return std::sqrt(e / static_cast<double>(to - from));
}

/// The amplitude of x[from, from + n) at `hz` (a DFT bin, unwindowed).
double amplitudeAt(std::span<const float> x, std::size_t from, std::size_t n, double hz)
{
    std::complex<double> sum{0.0, 0.0};
    const double w = 2.0 * std::numbers::pi * hz / static_cast<double>(rate);
    for (std::size_t i = 0; i < n; ++i)
    {
        sum += static_cast<double>(x[from + i]) * std::polar(1.0, -w * static_cast<double>(i));
    }
    return 2.0 * std::abs(sum) / static_cast<double>(n);
}

const char* ballisticsName(cp::Ballistics b)
{
    switch (b)
    {
    case cp::Ballistics::logBranching:
        return "log, branching";
    case cp::Ballistics::logDecoupled:
        return "log, decoupled";
    case cp::Ballistics::linearLevel:
        return "linear level";
    }
    return "";
}

const char* detectorName(cp::Detector d)
{
    return d == cp::Detector::peak ? "peak" : "RMS";
}

// --- 1: the laws ------------------------------------------------------------------------------------

void reportLaws()
{
    std::cout << "\n### 1. The laws: Ratio, and its gain reduction per 10 dB over the threshold, at the knob; then "
                 "the share of the knob under each ratio\n\n"
                 "| Law | 0 | 2.5 | 5 | 7.5 | 9 | 10 | under 2:1 | under 4:1 | under 10:1 |\n"
                 "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    struct RatioLaw
    {
        const char* name;
        float (*law)(float);
    };
    for (const auto& law : {
             RatioLaw{.name = "1 / (1 - 0.99 v) (the converter's)", .law = cp::ratioFor},
             RatioLaw{.name = "100^v", .law = cp::exponentialRatioFor},
         })
    {
        std::cout << "| " << law.name << " |";
        for (const float v : {0.0f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f})
        {
            const float r = law.law(v);
            std::cout << " " << fixed(r, r < 10.0f ? 2 : 1) << ":1 (" << fixed(10.0 * cp::slopeFor(r), 1) << ") |";
        }
        for (const float bound : {2.0f, 4.0f, 10.0f})
        {
            int under = 0;
            for (int i = 0; i <= 1000; ++i)
            {
                under += law.law(static_cast<float>(i) / 1000.0f) < bound ? 1 : 0;
            }
            std::cout << " " << fixed(under / 10.01, 0) << "% |";
        }
        std::cout << "\n";
    }

    std::cout << "\nAttack (0.1-300 ms) and Release (1-500 ms), ms at the knob, and the share of the knob under 1, 10 "
                 "and 100 ms\n\n"
                 "| Knob | Law | 0 | 2.5 | 5 | 7.5 | 10 | under 1 ms | under 10 ms | under 100 ms |\n"
                 "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    struct TimeLaw
    {
        const char* knob;
        const char* name;
        float low;
        float high;
        bool exponential;
    };
    for (const auto& law : {
             TimeLaw{.knob = "Attack", .name = "exponential", .low = 0.1f, .high = 300.0f, .exponential = true},
             TimeLaw{.knob = "Attack", .name = "linear", .low = 0.1f, .high = 300.0f, .exponential = false},
             TimeLaw{.knob = "Release", .name = "exponential", .low = 1.0f, .high = 500.0f, .exponential = true},
             TimeLaw{.knob = "Release", .name = "linear", .low = 1.0f, .high = 500.0f, .exponential = false},
         })
    {
        const auto at = [&](float v)
        {
            return law.exponential ? law.low * std::pow(law.high / law.low, v) : law.low + ((law.high - law.low) * v);
        };
        std::cout << "| " << law.knob << " | " << law.name << " |";
        for (const float v : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        {
            const float ms = at(v);
            std::cout << " " << fixed(ms, ms < 10.0f ? 2 : 1) << " |";
        }
        for (const float bound : {1.0f, 10.0f, 100.0f})
        {
            int under = 0;
            for (int i = 0; i <= 1000; ++i)
            {
                under += at(static_cast<float>(i) / 1000.0f) < bound ? 1 : 0;
            }
            std::cout << " " << fixed(under / 10.01, 0) << "% |";
        }
        std::cout << "\n";
    }
}

// --- 2: the static curve -----------------------------------------------------------------------------

void reportCurve()
{
    std::cout
        << "\n### 2. The static curve: the output's peak (dBFS) against a 1 kHz sine's peak, Threshold -20 dB, "
           "Attack 1 ms, Release 200 ms, the last 100 ms of 1 s\n\n"
           "| Input | 4:1, peak, hard | 100:1, peak, hard | 100:1, peak, soft 6 dB | 100:1, RMS, hard | 100:1, peak, "
           "automatic make-up |\n|---:|---:|---:|---:|---:|---:|\n";
    struct Column
    {
        cp::Settings settings;
        float ratio = 1.0f;
    };
    const cp::Settings plain;
    const std::array columns{
        Column{.settings = plain, .ratio = 4.0f},
        Column{.settings = plain, .ratio = 100.0f},
        Column{.settings = {.knee = cp::Knee::soft}, .ratio = 100.0f},
        Column{.settings = {.detector = cp::Detector::rms}, .ratio = 100.0f},
        Column{.settings = {.makeUp = cp::MakeUp::automatic}, .ratio = 100.0f},
    };
    for (const double inDb : {-40.0, -30.0, -23.0, -20.0, -17.0, -10.0, 0.0, 6.0})
    {
        const auto x = anoesis::test::sine(1000.0, rate, 48000, std::pow(10.0, inDb / 20.0));
        std::cout << "| " << fixed(inDb, 0) << " |";
        for (const auto& c : columns)
        {
            auto p = make(c.settings, {.ratio = c.ratio, .attackSeconds = 0.001f, .releaseSeconds = 0.2f});
            const auto out = renderStereo(p, monoBuffer(x));
            std::cout << " " << fixed(db(peakIn(out.channel(0), 43200, 48000)), 2) << " |";
        }
        std::cout << "\n";
    }
}

// --- 3: the times ----------------------------------------------------------------------------------------

/// The gain reduction's trace for a constant level stepping from -40 dBFS to
/// `overDb` over the threshold at 0.5 s and back at 1 s.
std::vector<float> stepTrace(const cp::Settings& s, float ratio, double overDb, float attack, float release)
{
    constexpr std::size_t step = 24000;
    auto p = make(s, {.thresholdDb = -20.0f, .ratio = ratio, .attackSeconds = attack, .releaseSeconds = release});
    Buffer b{2, 1};
    std::vector<float> trace(3 * step);
    const auto loud = static_cast<float>(std::pow(10.0, (-20.0 + overDb) / 20.0));
    for (std::size_t i = 0; i < trace.size(); ++i)
    {
        const float v = i >= step && i < 2 * step ? loud : 0.01f;
        b.channel(0)[0] = v;
        b.channel(1)[0] = v;
        p.process(b.block());
        trace[i] = p.gainReductionDbNow(0);
    }
    return trace;
}

/// ms from `from` until the trace has gone `fraction` of the way from its
/// value at `from` to its value at `to - 1`.
double msTo(const std::vector<float>& trace, std::size_t from, std::size_t to, double fraction)
{
    const double start = trace[from - 1];
    const double end = trace[to - 1];
    for (std::size_t i = from; i < to; ++i)
    {
        if ((trace[i] - start) / (end - start) >= fraction)
        {
            return 1000.0 * static_cast<double>(i + 1 - from) / static_cast<double>(rate);
        }
    }
    return std::numeric_limits<double>::infinity();
}

void reportTimes()
{
    std::cout << "\n### 3. The times: a constant level stepping from -40 dBFS to 10, 20 or 30 dB over Threshold "
                 "-20 dB and back; ms to 63% and 90% of the gain reduction's change (Attack 10 ms, Release 100 ms, "
                 "the knobs' times as time constants)\n\n"
                 "| Ballistics | Ratio | over | attack 63% | attack 90% | release 63% | release 90% |\n"
                 "|---|---:|---:|---:|---:|---:|---:|\n";
    constexpr std::size_t step = 24000;
    for (const auto b : {cp::Ballistics::logBranching, cp::Ballistics::logDecoupled, cp::Ballistics::linearLevel})
    {
        for (const float ratio : {4.0f, 100.0f})
        {
            for (const double over : {10.0, 20.0, 30.0})
            {
                const auto t = stepTrace({.ballistics = b}, ratio, over, 0.01f, 0.1f);
                const double e1 = 1.0 - std::exp(-1.0);
                std::cout << "| " << ballisticsName(b) << " | " << fixed(ratio, 0) << ":1 | " << fixed(over, 0)
                          << " dB | " << fixed(msTo(t, step, 2 * step, e1), 1) << " | "
                          << fixed(msTo(t, step, 2 * step, 0.9), 1) << " | "
                          << fixed(msTo(t, 2 * step, 3 * step, e1), 1) << " | "
                          << fixed(msTo(t, 2 * step, 3 * step, 0.9), 1) << " |\n";
            }
        }
    }
    const auto t = stepTrace({.timeMeaning = cp::TimeMeaning::ninetyPercent}, 100.0f, 20.0, 0.01f, 0.1f);
    std::cout << "| log, branching, the times as the time to 90% | 100:1 | 20 dB | "
              << fixed(msTo(t, step, 2 * step, 1.0 - std::exp(-1.0)), 1) << " | "
              << fixed(msTo(t, step, 2 * step, 0.9), 1) << " | "
              << fixed(msTo(t, 2 * step, 3 * step, 1.0 - std::exp(-1.0)), 1) << " | "
              << fixed(msTo(t, 2 * step, 3 * step, 0.9), 1) << " |\n";
}

// --- 4: distortion and aliasing --------------------------------------------------------------------------

constexpr std::size_t fftSize = 16384;

std::vector<float> steadyRender(const cp::Settings& s, const Knobs& k, double hz, double amplitude)
{
    const std::size_t warm = 48000;
    const auto x = anoesis::test::sine(hz, rate, warm + fftSize, amplitude);
    auto p = make(s, k);
    const auto out = renderStereo(p, monoBuffer(x));
    return {out.channel(0).begin() + static_cast<std::ptrdiff_t>(warm), out.channel(0).end()};
}

void reportDistortion()
{
    const auto window = anoesis::test::blackmanHarrisWindow(fftSize);
    std::cout << "\n### 4. Distortion: THD (%) of a 0 dBFS sine, Threshold -20 dB, 100:1, Attack 0.1 ms, by Release\n\n"
                 "| Detector | Ballistics | Release | 50 Hz | 200 Hz | 1 kHz |\n|---|---|---:|---:|---:|---:|\n";
    struct Row
    {
        cp::Detector detector;
        cp::Ballistics ballistics;
    };
    for (const auto& row : {
             Row{.detector = cp::Detector::peak, .ballistics = cp::Ballistics::logBranching},
             Row{.detector = cp::Detector::peak, .ballistics = cp::Ballistics::logDecoupled},
             Row{.detector = cp::Detector::peak, .ballistics = cp::Ballistics::linearLevel},
             Row{.detector = cp::Detector::rms, .ballistics = cp::Ballistics::logBranching},
         })
    {
        for (const float release : {0.001f, 0.01f, 0.1f})
        {
            std::cout << "| " << detectorName(row.detector) << " | " << ballisticsName(row.ballistics) << " | "
                      << fixed(1000.0 * release, 0) << " ms |";
            for (const double hz : {50.0, 200.0, 1000.0})
            {
                const double f0 = anoesis::test::coherentFrequency(hz, rate, fftSize);
                const auto y = steadyRender({.detector = row.detector, .ballistics = row.ballistics},
                                            {.attackSeconds = 0.0001f, .releaseSeconds = release}, f0, 1.0);
                std::cout << " " << fixed(100.0 * anoesis::test::measureThd(y, f0, rate, window, 40), 2) << " |";
            }
            std::cout << "\n";
        }
    }

    std::cout << "\nAliasing: non-harmonic power below 20 kHz re the harmonics, dB (a 0 dBFS sine, Threshold -20 dB, "
                 "100:1, Attack 0.1 ms, the peak detector, log branching)\n\n"
                 "| Sine | Release | 1x | 2x | 1x worst tone |\n|---:|---:|---:|---:|---:|\n";
    for (const double hz : {2500.0, 7000.0, 15000.0})
    {
        for (const float release : {0.001f, 0.01f, 0.1f})
        {
            const double f0 = anoesis::test::coherentFrequency(hz, rate, fftSize);
            std::cout << "| " << fixed(hz / 1000.0, 1) << " kHz | " << fixed(1000.0 * release, 0) << " ms |";
            anoesis::test::AliasingResult one{};
            for (const auto f : {OversamplingFactor::none, OversamplingFactor::two})
            {
                const auto y =
                    steadyRender({.oversampling = f}, {.attackSeconds = 0.0001f, .releaseSeconds = release}, f0, 1.0);
                const auto r = anoesis::test::measureAliasing(y, f0, rate, window, 20000.0);
                std::cout << " " << dbText(r.aliasToSignalDb) << " |";
                if (f == OversamplingFactor::none)
                {
                    one = r;
                }
            }
            std::cout << " " << dbText(one.worstAliasDb) << " at " << fixed(one.worstAliasHz / 1000.0, 2) << " kHz |\n";
        }
    }
}

// --- 5: transients ----------------------------------------------------------------------------------------

/// A drum-like hit: white noise under a 1 ms rise and a 60 ms decay, peak
/// near 0 dBFS, after 0.2 s of silence.
std::vector<float> drumHit()
{
    std::vector<float> x(static_cast<std::size_t>(0.6 * rate), 0.0f);
    anoesis::dsp::Random random{11};
    const auto start = static_cast<std::size_t>(0.2 * rate);
    for (std::size_t i = start; i < x.size(); ++i)
    {
        const double t = static_cast<double>(i - start) / rate;
        const double env = std::min(1.0, t / 0.001) * std::exp(-t / 0.06);
        x[i] = static_cast<float>(env * random.nextBipolar());
    }
    const double peak = peakIn(x, 0, x.size());
    for (auto& v : x)
    {
        v = static_cast<float>(v / peak);
    }
    return x;
}

void reportTransients()
{
    const auto x = drumHit();
    std::cout
        << "\n### 5. Transients: a drum hit (noise, 1 ms rise, 60 ms decay, 0 dBFS peak), Threshold -20 dB, 100:1, "
           "Release 100 ms: the output's peak, dBFS (the curve's -19.8), and the time it stays more than 1 dB "
           "over the curve's level, ms\n\n"
           "| Detector | Lookahead | Attack 0.1 ms | 1 ms | 10 ms | 30 ms |\n|---|---|---:|---:|---:|---:|\n";
    for (const auto d : {cp::Detector::peak, cp::Detector::rms})
    {
        for (const float ahead : {0.0f, 0.001f})
        {
            std::cout << "| " << detectorName(d) << " | " << (ahead > 0.0f ? "1 ms" : "none") << " |";
            for (const float attack : {0.0001f, 0.001f, 0.01f, 0.03f})
            {
                auto p = make({.detector = d, .lookaheadSeconds = ahead}, {.attackSeconds = attack});
                const auto out = renderStereo(p, monoBuffer(x));
                const double peak = peakIn(out.channel(0), 0, x.size());
                // Samples whose level is more than 1 dB over what the curve
                // allows for the input at the same point (lookahead aligned).
                const auto shift = static_cast<std::size_t>(std::lround(ahead * rate));
                std::size_t over = 0;
                for (std::size_t i = shift; i < x.size(); ++i)
                {
                    const double in = std::fabs(x[i - shift]);
                    const double inDb = db(in);
                    const double allowed = inDb > -20.0 ? -20.0 + ((inDb + 20.0) / 100.0) : inDb;
                    over += in > 0.0 && db(std::fabs(out.channel(0)[i])) > allowed + 1.0 ? 1U : 0U;
                }
                std::cout << " " << fixed(db(peak), 1) << " (" << fixed(1000.0 * static_cast<double>(over) / rate, 1)
                          << ") |";
            }
            std::cout << "\n";
        }
    }
}

// --- 6: stereo --------------------------------------------------------------------------------------------

void reportStereo()
{
    std::cout << "\n### 6. Stereo: a 1 kHz sine at -30 dBFS in both channels, and a 200 Hz sine at 0 dBFS on the left "
                 "only from 0.5 to 1.5 s; Threshold -20 dB, 10:1, Attack 1 ms, Release 100 ms. The 1 kHz sine's level "
                 "in each channel while the left is loud, dB re its level before, and its image (L - R)\n\n"
                 "| Link | left | right | image, L - R |\n|---|---:|---:|---:|\n";
    const auto n = static_cast<std::size_t>(2.0 * rate);
    Buffer in{2, n};
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double>(i) / rate;
        const double quiet = 0.0316 * std::sin(2.0 * std::numbers::pi * 1000.0 * t);
        const double loud = t >= 0.5 && t < 1.5 ? std::sin(2.0 * std::numbers::pi * 200.0 * t) : 0.0;
        in.channel(0)[i] = static_cast<float>(quiet + loud);
        in.channel(1)[i] = static_cast<float>(quiet);
    }
    struct Row
    {
        const char* name;
        cp::StereoLink link;
    };
    for (const auto& row : {
             Row{.name = "linked, max", .link = cp::StereoLink::maxLinked},
             Row{.name = "linked, power", .link = cp::StereoLink::powerLinked},
             Row{.name = "unlinked", .link = cp::StereoLink::unlinked},
         })
    {
        auto p = make({.link = row.link}, {.ratio = 10.0f});
        const auto out = renderStereo(p, in);
        const auto before = static_cast<std::size_t>(0.2 * rate);
        const auto during = static_cast<std::size_t>(1.0 * rate);
        constexpr std::size_t length = 9600; // 200 ms: whole periods of both
        const double l = db(amplitudeAt(out.channel(0), during, length, 1000.0) /
                            amplitudeAt(out.channel(0), before, length, 1000.0));
        const double r = db(amplitudeAt(out.channel(1), during, length, 1000.0) /
                            amplitudeAt(out.channel(1), before, length, 1000.0));
        std::cout << "| " << row.name << " | " << fixed(l, 1) << " | " << fixed(r, 1) << " | " << fixed(l - r, 1)
                  << " |\n";
    }
}

// --- 7: level and make-up ---------------------------------------------------------------------------------

/// A 110 Hz saw, 0 dBFS.
std::vector<float> saw(std::size_t n)
{
    std::vector<float> x(n);
    double phase = 0.0;
    for (auto& v : x)
    {
        v = static_cast<float>((2.0 * phase) - 1.0);
        phase += 110.0 / static_cast<double>(rate);
        phase -= std::floor(phase);
    }
    return x;
}

/// A plucked saw (0 dBFS, 150 ms decay) and three echoes 250 ms apart at -6,
/// -12 and -18 dB, as a delay's.
std::vector<float> pluckWithEchoes()
{
    const auto n = static_cast<std::size_t>(1.2 * rate);
    const auto s = saw(n);
    std::vector<float> x(n, 0.0f);
    const auto gap = static_cast<std::size_t>(0.25 * rate);
    for (std::size_t e = 0; e < 4; ++e)
    {
        const double g = std::pow(0.5, static_cast<double>(e));
        for (std::size_t i = 0; i + (e * gap) < n; ++i)
        {
            const double t = static_cast<double>(i) / rate;
            x[i + (e * gap)] += static_cast<float>(g * std::exp(-t / 0.05) * s[i]);
        }
    }
    return x;
}

void reportLevel()
{
    std::cout
        << "\n### 7. Level and make-up: a sustained 0 dBFS 110 Hz saw's level (RMS over its last second), and a "
           "pluck with three echoes (-6, -12, -18 dB, 250 ms apart): the pluck's level and the third echo's (RMS over "
           "100 ms from each onset), dB re the dry, and the pluck-to-echo range (the dry's "
        << fixed(db(rmsIn(pluckWithEchoes(), 0, 4800) / rmsIn(pluckWithEchoes(), 36000, 40800)), 1)
        << " dB); Attack 1 ms, Release 100 ms\n\n"
           "| Make-up | Threshold | Ratio | saw | pluck | echo 3 | range |\n|---|---:|---:|---:|---:|---:|---:|\n";
    const auto sustained = saw(static_cast<std::size_t>(2.0 * rate));
    const auto pluck = pluckWithEchoes();
    const auto gap = static_cast<std::size_t>(0.25 * rate);
    constexpr std::size_t window = 4800;
    const auto dryPluck = rmsIn(pluck, 0, window);
    const auto dryEcho = rmsIn(pluck, 3 * gap, (3 * gap) + window);
    for (const auto m : {cp::MakeUp::none, cp::MakeUp::automatic})
    {
        for (const float t : {-10.0f, -20.0f, -30.0f})
        {
            for (const float r : {4.0f, 100.0f})
            {
                auto a = make({.makeUp = m}, {.thresholdDb = t, .ratio = r});
                const auto sawOut = renderStereo(a, monoBuffer(sustained));
                auto b = make({.makeUp = m}, {.thresholdDb = t, .ratio = r});
                const auto pluckOut = renderStereo(b, monoBuffer(pluck));
                const double sawDb = db(rmsIn(sawOut.channel(0), 48000, 96000) / rmsIn(sustained, 48000, 96000));
                const double pDb = db(rmsIn(pluckOut.channel(0), 0, window) / dryPluck);
                const double eDb = db(rmsIn(pluckOut.channel(0), 3 * gap, (3 * gap) + window) / dryEcho);
                std::cout << "| " << (m == cp::MakeUp::none ? "none" : "automatic") << " | " << fixed(t, 0) << " | "
                          << fixed(r, 0) << ":1 | " << fixed(sawDb, 1) << " | " << fixed(pDb, 1) << " | "
                          << fixed(eDb, 1) << " | " << fixed(db(dryPluck / dryEcho) + pDb - eDb, 1) << " |\n";
            }
        }
    }
    std::cout << "\nThe onset under automatic make-up: a 0 dBFS saw from silence, Threshold -30 dB, 100:1, Release "
                 "100 ms: the output's peak in its first 20 ms, dBFS\n\n"
                 "| Attack | 0.1 ms | 1 ms | 10 ms | 100 ms | 300 ms |\n|---|---:|---:|---:|---:|---:|\n| peak |";
    for (const float attack : {0.0001f, 0.001f, 0.01f, 0.1f, 0.3f})
    {
        auto p =
            make({.makeUp = cp::MakeUp::automatic}, {.thresholdDb = -30.0f, .ratio = 100.0f, .attackSeconds = attack});
        const auto out = renderStereo(p, monoBuffer(sustained));
        std::cout << " " << fixed(db(peakIn(out.channel(0), 0, 960)), 1) << " |";
    }
    std::cout << "\n";
}

// --- 8, 9: changes -----------------------------------------------------------------------------------------

template <typename Before, typename Change>
Buffer renderAround(cp::Compressor& p, const std::vector<float>& x, std::size_t at, Before before, Change change)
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

/// A 220 Hz sine at -6 dBFS faded in over 50 ms.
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

void apply(cp::Compressor& q, const Knobs& a)
{
    q.setThresholdDb(a.thresholdDb);
    q.setRatio(a.ratio);
    q.setAttackSeconds(a.attackSeconds);
    q.setReleaseSeconds(a.releaseSeconds);
}

double stepClick(const cp::Settings& s, const Knobs& before, const Knobs& after, const std::vector<float>& x,
                 std::size_t at)
{
    const auto none = [](cp::Compressor&) {};
    auto steadyBefore = make(s, before);
    const auto from = renderAround(steadyBefore, x, at, none, none);
    auto steadyAfter = make(s, after);
    const auto to = renderAround(steadyAfter, x, at, none, none);
    auto p = make(s, before);
    const auto y = renderAround(p, x, at, none, [&](cp::Compressor& q) { apply(q, after); });
    return transitionClickDb(y, from, to, at);
}

void reportSteps()
{
    const auto n = static_cast<std::size_t>(1.2 * rate);
    const auto at = static_cast<std::size_t>(0.8 * rate);
    const auto x = softSine(n);
    std::cout << "\n### 8. A knob step: the click (energy above 1 kHz of the render less a 50 ms crossfade between the "
                 "steady renders, re a unit step's, dB), a 220 Hz sine at -6 dBFS, the step at 0.8 s; from Threshold "
                 "-20 dB, 10:1, Attack 10 ms, Release 100 ms (12.6 dB of reduction)\n\n"
                 "| Step | Attack | stepped | 10 ms ramp | 50 ms ramp |\n|---|---:|---:|---:|---:|\n";
    struct Step
    {
        const char* name = "";
        Knobs after;
    };
    const Knobs base{.thresholdDb = -20.0f, .ratio = 10.0f, .attackSeconds = 0.01f, .releaseSeconds = 0.1f};
    const cp::Settings tenMs{.rampSeconds = 0.01f};
    for (const float attack : {0.01f, 0.0001f})
    {
        Knobs from = base;
        from.attackSeconds = attack;
        const auto with = [&](auto f)
        {
            Knobs k = from;
            f(k);
            return k;
        };
        for (const auto& step :
             {
                 Step{.name = "Threshold -20 -> -10 dB", .after = with([](Knobs& k) { k.thresholdDb = -10.0f; })},
                 Step{.name = "Threshold -20 -> -30 dB", .after = with([](Knobs& k) { k.thresholdDb = -30.0f; })},
                 Step{.name = "Ratio 10:1 -> 2:1", .after = with([](Knobs& k) { k.ratio = 2.0f; })},
                 Step{.name = "Ratio 10:1 -> 100:1", .after = with([](Knobs& k) { k.ratio = 100.0f; })},
                 Step{.name = "Attack -> 1 ms", .after = with([](Knobs& k) { k.attackSeconds = 0.001f; })},
                 Step{.name = "Release 100 -> 20 ms", .after = with([](Knobs& k) { k.releaseSeconds = 0.02f; })},
             })
        {
            std::cout << "| " << step.name << " | " << fixed(1000.0 * attack, 1) << " ms | "
                      << dbText(stepClick({.rampSeconds = 0.0f}, from, step.after, x, at)) << " | "
                      << dbText(stepClick(tenMs, from, step.after, x, at)) << " | "
                      << dbText(stepClick({.rampSeconds = 0.05f}, from, step.after, x, at)) << " |\n";
        }
    }
}

void reportSwitch()
{
    const auto n = static_cast<std::size_t>(1.2 * rate);
    const auto at = static_cast<std::size_t>(0.8 * rate);
    const auto x = softSine(n);
    const auto none = [](cp::Compressor&) {};
    const auto off = [](cp::Compressor& p)
    {
        p.setEnabled(false);
    };
    const auto startOff = [](cp::Compressor& p)
    {
        p.setEnabledImmediately(false);
    };
    const auto on = [](cp::Compressor& p)
    {
        p.setEnabled(true);
    };
    const auto dry = monoBuffer(x);
    std::cout
        << "\n### 9. The switch at a sample: the click (as table 8; Threshold -20 dB, 10:1, Release 100 ms, 12.6 dB "
           "of reduction), against a 50 ms crossfade to or from the compressor running all along\n\n"
           "| Switching | Attack | on -> off | off -> on |\n|---|---:|---:|---:|\n";
    for (const auto switching : {cp::Switching::skip, cp::Switching::crossfade})
    {
        for (const float attack : {0.0001f, 0.01f})
        {
            const cp::Settings s{.switching = switching};
            const Knobs k{.ratio = 10.0f, .attackSeconds = attack};
            auto steadyOn = make(s, k);
            const auto onOut = renderAround(steadyOn, x, at, none, none);
            auto down = make(s, k);
            const auto yDown = renderAround(down, x, at, none, off);
            auto up = make(s, k);
            const auto yUp = renderAround(up, x, at, startOff, on);
            std::cout << "| " << (switching == cp::Switching::skip ? "skip" : "10 ms crossfade") << " | "
                      << fixed(1000.0 * attack, 1) << " ms | " << dbText(transitionClickDb(yDown, onOut, dry, at))
                      << " | " << dbText(transitionClickDb(yUp, dry, onOut, at)) << " |\n";
        }
    }
}

// --- 10: silence -----------------------------------------------------------------------------------------

bool isSubnormal(float v)
{
    return std::fpclassify(v) == FP_SUBNORMAL;
}

void reportSilence()
{
    std::cout << "\n### 10. Silence: after 1 s of a 200 Hz sine at 0 dBFS (Threshold -30 dB, 100:1, 29.7 dB of "
                 "reduction), the time to rest (every state exactly 0), s, and the samples with a subnormal state on "
                 "the way (no FTZ)\n\n"
                 "| Detector | Ballistics | Release | Flushed | at rest | subnormal samples |\n"
                 "|---|---|---:|---|---:|---:|\n";
    struct Row
    {
        cp::Detector detector;
        cp::Ballistics ballistics;
    };
    const auto tone = anoesis::test::sine(200.0, rate, 48000, 1.0);
    for (const auto& row : {
             Row{.detector = cp::Detector::peak, .ballistics = cp::Ballistics::logBranching},
             Row{.detector = cp::Detector::peak, .ballistics = cp::Ballistics::linearLevel},
             Row{.detector = cp::Detector::rms, .ballistics = cp::Ballistics::logBranching},
         })
    {
        for (const float release : {0.001f, 0.1f, 0.5f})
        {
            struct FlushRow
            {
                const char* name;
                cp::Flush flush;
            };
            for (const auto& f : {
                     FlushRow{.name = "gain 1 to the bit (2^-22 dB; levels 2^-30)", .flush = cp::Flush::gainUlp},
                     FlushRow{.name = "FLT_MIN", .flush = cp::Flush::fltMin},
                     FlushRow{.name = "never", .flush = cp::Flush::never},
                 })
            {
                auto p = make({.detector = row.detector, .ballistics = row.ballistics, .flush = f.flush},
                              {.thresholdDb = -30.0f, .releaseSeconds = release});
                static_cast<void>(renderStereo(p, monoBuffer(tone)));
                const double seconds = 240.0;
                const auto limit = static_cast<std::size_t>(seconds * rate);
                Buffer zero{2, 1};
                std::size_t rest = 0;
                std::size_t subnormals = 0;
                for (std::size_t i = 0; i < limit && rest == 0; ++i)
                {
                    zero.channel(0)[0] = 0.0f;
                    zero.channel(1)[0] = 0.0f;
                    p.process(zero.block());
                    const auto& d = p.detectorState(0);
                    subnormals += isSubnormal(d.reduction) || isSubnormal(d.level) || isSubnormal(d.meanSquare) ||
                                          isSubnormal(d.held)
                                      ? 1U
                                      : 0U;
                    rest = p.isAtRest() ? i + 1 : 0;
                }
                std::cout << "| " << detectorName(row.detector) << " | " << ballisticsName(row.ballistics) << " | "
                          << fixed(1000.0 * release, 0) << " ms | " << f.name << " | "
                          << (rest == 0 ? "> " + fixed(seconds, 0) : fixed(static_cast<double>(rest) / rate, 2))
                          << " | " << subnormals << " |\n";
            }
        }
    }
}

// --- 11: after the delay ----------------------------------------------------------------------------------

void reportAfterDelay()
{
    namespace dl = anoesis::test::delay;
    std::cout
        << "\n### 11. After the delay: a 110 Hz saw pluck (0 dBFS, 50 ms decay) every 2 s through the delay "
           "(1/8 at 120 BPM, Dry/Wet 30%), then the compressor (Threshold -20 dB, Attack 1 ms, Release 100 ms); "
           "the echoes' level between the plucks (RMS from 0.3 to 1.9 s after each) re the pluck's (RMS over its first "
           "50 ms), dB\n\n"
           "| Feedback | Ratio | the delay's output | compressed | the echoes raised by |\n"
           "|---:|---:|---:|---:|---:|\n";
    const auto n = static_cast<std::size_t>(8.0 * rate);
    const auto s = saw(n);
    std::vector<float> x(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = std::fmod(static_cast<double>(i) / rate, 2.0);
        x[i] = static_cast<float>(std::exp(-t / 0.05) * s[i]);
    }
    for (const float feedback : {0.5f, 1.0f})
    {
        dl::Delay d;
        d.setTimesImmediately(0.25f, 0.25f);
        d.setFeedbackImmediately(feedback);
        d.setDryWetImmediately(0.3f);
        d.prepare({.sampleRate = rate, .maxBlockSize = hostBlock, .numChannels = 2});
        auto delayed = monoBuffer(x);
        anoesis::dsp::processInChunks(d, delayed.block(), hostBlock);
        const auto range = [&](const Buffer& b)
        {
            const auto from = static_cast<std::size_t>(6.3 * rate);
            const auto to = static_cast<std::size_t>(7.9 * rate);
            const auto onset = static_cast<std::size_t>(6.0 * rate);
            return db(rmsIn(b.channel(0), from, to) / rmsIn(b.channel(0), onset, onset + 2400));
        };
        for (const float ratio : {4.0f, 100.0f})
        {
            const cp::Settings decided;
            auto p = make(decided, {.ratio = ratio});
            const auto out = renderStereo(p, delayed);
            std::cout << "| " << fixed(100.0 * feedback, 0) << "% | " << fixed(ratio, 0) << ":1 | "
                      << fixed(range(delayed), 1) << " | " << fixed(range(out), 1) << " | "
                      << fixed(range(out) - range(delayed), 1) << " |\n";
        }
    }
}

} // namespace

TEST_CASE("Compressor report: the stage-1 candidates", "[.][compressor-report]")
{
    std::cout << "\n## The compressor's stage-1 candidates (docs/dsp/compressor.md)\n";
    reportLaws();
    reportCurve();
    reportTimes();
    reportDistortion();
    reportTransients();
    reportStereo();
    reportLevel();
    reportSteps();
    reportSwitch();
    reportSilence();
    reportAfterDelay();
    SUCCEED();
}
