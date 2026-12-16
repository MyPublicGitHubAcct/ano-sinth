// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The reverb report (M1.7 task 5, stage 1; docs/dsp/reverb.md): measures the
// candidates in reverb_candidates.hpp and prints the doc's tables.
//
//  1. Size: the decay time (T60) across the knob, each topology and law.
//  2. The sample rate: the decay and the treble's decay at three rates.
//  3. Damp: the decay in four octave bands across the knob, each law.
//  4. The tail's texture: onset, echo density and colouration.
//  5. The level: the wet's steady power and its onset across Size.
//  6. Stereo: the tail's correlation at three Widths; a panned input.
//  7. Dry/Wet: the output's level at three settings, each law.
//  8. A knob step: the click, stepped or ramped; PreDelay's changes.
//  9. The switch: the click at a toggle, skip against crossfade.
// 10. Silence: the time to -120 dB and to exact zero, by flush threshold.
//
// Hidden from the default run; run it in an optimised build (about 20 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[reverb-report]"
//
// CPU: the "[reverb]" benchmarks (tools/bench.sh "[reverb]").

#include "../filters/filter_control_support.hpp"
#include "reverb_candidates.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/math/random.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/fft.hpp>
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

namespace rv = anoesis::test::reverb;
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

const char* topologyName(rv::Topology t)
{
    switch (t)
    {
    case rv::Topology::combs:
        return "parallel combs";
    case rv::Topology::fdn:
        return "FDN";
    case rv::Topology::plate:
        return "plate";
    }
    return "";
}

const char* dampName(rv::DampLaw d)
{
    switch (d)
    {
    case rv::DampLaw::decayShelf:
        return "ratio, shelf";
    case rv::DampLaw::decayRatio:
        return "ratio, one-pole";
    case rv::DampLaw::coefficient:
        return "coefficient";
    case rv::DampLaw::cutoff:
        return "cutoff";
    }
    return "";
}

const char* modulationName(rv::Topology t, bool modulated)
{
    if (t == rv::Topology::combs)
    {
        return "-";
    }
    return modulated ? "yes" : "no";
}

const char* inputName(rv::Topology t, rv::Input input)
{
    if (t == rv::Topology::plate)
    {
        return "mono (its tank)";
    }
    return input == rv::Input::stereo ? "stereo" : "mono";
}

const char* levelName(rv::Level l)
{
    switch (l)
    {
    case rv::Level::power:
        return "power";
    case rv::Level::half:
        return "half";
    case rv::Level::none:
        return "none";
    }
    return "";
}

constexpr std::array<rv::Topology, 3> topologies{rv::Topology::combs, rv::Topology::fdn, rv::Topology::plate};

struct Knobs
{
    float size = 0.5f;
    float damp = 0.0f;
    float predelayMs = 0.0f;
    float width = 1.0f;
    float dryWet = 1.0f;
};

rv::Reverb make(const rv::Settings& settings, const Knobs& k, float sampleRate = rate)
{
    rv::Reverb p{settings};
    p.setSizeImmediately(k.size);
    p.setDampImmediately(k.damp);
    p.setPredelayImmediately(k.predelayMs);
    p.setWidthImmediately(k.width);
    p.setDryWetImmediately(k.dryWet);
    p.prepare({.sampleRate = sampleRate, .maxBlockSize = hostBlock, .numChannels = 2});
    return p;
}

Buffer renderStereo(rv::Reverb& p, Buffer b)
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

/// The wet's response to a unit impulse on both channels, `seconds` long.
Buffer impulseResponse(const rv::Settings& s, Knobs k, double seconds, float sampleRate = rate)
{
    k.dryWet = 1.0f;
    auto p = make(s, k, sampleRate);
    Buffer b{2, static_cast<std::size_t>(seconds * sampleRate)};
    b.channel(0)[0] = 1.0f;
    b.channel(1)[0] = 1.0f;
    return renderStereo(p, std::move(b));
}

/// The decay time expected (s): the law's, or the feedback law's on the
/// loops' mean length.
double expectedDecay(const rv::Settings& s, float size, float sampleRate)
{
    if (s.sizeLaw == rv::SizeLaw::decayTime)
    {
        return rv::decaySecondsFor(s, size);
    }
    auto p = make(s, {.size = size}, sampleRate);
    double mean = 0.0;
    const auto loops = p.loops();
    for (const auto& loop : loops)
    {
        mean += static_cast<double>(loop.length);
    }
    mean /= static_cast<double>(loops.size());
    return -3.0 * mean / (sampleRate * std::log10(rv::feedbackGainFor(size)));
}

/// T60 from the Schroeder integral: three times the time from -5 to -25 dB.
/// NaN if the energy never falls 25 dB.
double decayFromEnergy(const std::vector<double>& energy, double sampleRate)
{
    const auto n = energy.size();
    std::vector<double> edc(n + 1, 0.0);
    for (std::size_t i = n; i-- > 0;)
    {
        edc[i] = edc[i + 1] + energy[i];
    }
    const double total = edc[0];
    std::size_t at5 = 0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double db = 10.0 * std::log10(edc[i] / total);
        if (at5 == 0 && db <= -5.0)
        {
            at5 = i;
        }
        if (db <= -25.0)
        {
            return 3.0 * static_cast<double>(i - at5) / sampleRate;
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

std::vector<double> energyOf(const Buffer& ir)
{
    std::vector<double> e(ir.numSamples());
    for (std::size_t i = 0; i < e.size(); ++i)
    {
        const double l = ir.channel(0)[i];
        const double r = ir.channel(1)[i];
        e[i] = (l * l) + (r * r);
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

double bandDecay(const Buffer& ir, double hz, double sampleRate)
{
    const auto l = octaveBand(ir.channel(0), hz, sampleRate);
    const auto r = octaveBand(ir.channel(1), hz, sampleRate);
    std::vector<double> e(l.size());
    for (std::size_t i = 0; i < e.size(); ++i)
    {
        e[i] = (l[i] * l[i]) + (r[i] * r[i]);
    }
    return decayFromEnergy(e, sampleRate);
}

std::string secondsText(double s)
{
    if (!std::isfinite(s))
    {
        return "-";
    }
    return s < 10.0 ? fixed(s, 2) : fixed(s, 1);
}

// --- 1, 2: Size and the rate ------------------------------------------------------------------------

void reportSize()
{
    std::cout << "\n### 1. Size: the decay time T60 (s, from the Schroeder integral's -5 to -25 dB) at five "
                 "positions, the share of the knob below 2 s, and the step from Size 9 to 10 (Damp 0, 48 kHz, "
                 "the FDN and the plate modulated)\n\n"
                 "| Topology | Size's law | 0 | 2.5 | 5 | 7.5 | 10 | knob below 2 s | 9 -> 10 |\n"
                 "|---|---|---:|---:|---:|---:|---:|---:|---:|\n";
    for (const auto topology : topologies)
    {
        for (const auto law : {rv::SizeLaw::decayTime, rv::SizeLaw::feedback})
        {
            const rv::Settings s{.topology = topology, .sizeLaw = law};
            std::cout << "| " << topologyName(topology) << " | "
                      << (law == rv::SizeLaw::decayTime ? "decay time" : "feedback") << " |";
            const auto measure = [&](float size)
            {
                const double expected = expectedDecay(s, size, rate);
                const double seconds = std::min(60.0, (0.6 * expected) + 0.5);
                return decayFromEnergy(energyOf(impulseResponse(s, {.size = size}, seconds)), rate);
            };
            for (const float size : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
            {
                std::cout << " " << secondsText(measure(size)) << " |";
            }
            // The share below 2 s and the last step, from the law's own
            // curve (the measurements above agree with it to a few %).
            std::size_t below = 0;
            for (std::size_t k = 0; k <= 100; ++k)
            {
                below += expectedDecay(s, static_cast<float>(k) / 100.0f, rate) < 2.0 ? 1U : 0U;
            }
            const double ratio = expectedDecay(s, 1.0f, rate) / expectedDecay(s, 0.9f, rate);
            std::cout << " " << below << "% | x" << fixed(ratio, 2) << " |\n";
        }
    }
}

void reportRate()
{
    std::cout << "\n### 2. The sample rate: the onset (ms, as table 4) and T60 (s) in the 500 Hz and 8 kHz octaves, "
                 "at Size 5 (2.53 s under the decay-time law), Damp 5, unmodulated\n\n"
                 "| Topology | Lengths | Size's law | Damp's law | Rate | onset | 500 Hz | 8 kHz | 8 kHz / 500 Hz |\n"
                 "|---|---|---|---|---:|---:|---:|---:|---:|\n";
    struct Row
    {
        rv::Topology topology;
        bool scale;
        rv::SizeLaw size;
        rv::DampLaw damp;
    };
    for (const auto& row : {
             Row{
                 .topology = rv::Topology::combs,
                 .scale = true,
                 .size = rv::SizeLaw::decayTime,
                 .damp = rv::DampLaw::decayShelf,
             },
             Row{
                 .topology = rv::Topology::combs,
                 .scale = false,
                 .size = rv::SizeLaw::decayTime,
                 .damp = rv::DampLaw::decayShelf,
             },
             Row{
                 .topology = rv::Topology::combs,
                 .scale = false,
                 .size = rv::SizeLaw::feedback,
                 .damp = rv::DampLaw::coefficient,
             },
             Row{
                 .topology = rv::Topology::combs,
                 .scale = true,
                 .size = rv::SizeLaw::decayTime,
                 .damp = rv::DampLaw::coefficient,
             },
             Row{
                 .topology = rv::Topology::fdn,
                 .scale = true,
                 .size = rv::SizeLaw::decayTime,
                 .damp = rv::DampLaw::decayShelf,
             },
             Row{
                 .topology = rv::Topology::fdn,
                 .scale = true,
                 .size = rv::SizeLaw::decayTime,
                 .damp = rv::DampLaw::cutoff,
             },
             Row{
                 .topology = rv::Topology::plate,
                 .scale = true,
                 .size = rv::SizeLaw::decayTime,
                 .damp = rv::DampLaw::decayShelf,
             },
         })
    {
        for (const float r : {44100.0f, 48000.0f, 96000.0f})
        {
            const rv::Settings s{
                .topology = row.topology,
                .sizeLaw = row.size,
                .dampLaw = row.damp,
                .modulated = false,
                .scaleToRate = row.scale,
            };
            const auto ir = impulseResponse(s, {.size = 0.5f, .damp = 0.5f}, 5.0, r);
            const auto h = ir.channel(0);
            float peak = 0.0f;
            for (const float v : h)
            {
                peak = std::max(peak, std::fabs(v));
            }
            std::size_t onset = 0;
            while (onset < h.size() && std::fabs(h[onset]) < 0.01f * peak)
            {
                ++onset;
            }
            const double lo = bandDecay(ir, 500.0, r);
            const double hi = bandDecay(ir, 8000.0, r);
            std::cout << "| " << topologyName(row.topology) << " | " << (row.scale ? "in seconds" : "in samples")
                      << " | " << (row.size == rv::SizeLaw::decayTime ? "decay time" : "feedback") << " | "
                      << dampName(row.damp) << " | " << fixed(r / 1000.0, 1) << " kHz | "
                      << fixed(1000.0 * static_cast<double>(onset) / r, 1) << " | " << secondsText(lo) << " | "
                      << secondsText(hi) << " | " << fixed(hi / lo, 2) << " |\n";
        }
    }
}

// --- 3: Damp ----------------------------------------------------------------------------------------

void reportDamp()
{
    std::cout << "\n### 3. Damp: T60 (s) in four octave bands at five positions (the FDN unmodulated, Size 5: "
                 "2.53 s at DC, 48 kHz)\n\n"
                 "| Damp's law | Damp | 250 Hz | 1 kHz | 4 kHz | 8 kHz | 8 kHz / 250 Hz |\n"
                 "|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto law :
         {rv::DampLaw::decayShelf, rv::DampLaw::decayRatio, rv::DampLaw::coefficient, rv::DampLaw::cutoff})
    {
        for (const float damp : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
        {
            const rv::Settings s{.topology = rv::Topology::fdn, .dampLaw = law, .modulated = false};
            const auto ir = impulseResponse(s, {.size = 0.5f, .damp = damp}, 3.0);
            const double a = bandDecay(ir, 250.0, rate);
            const double d = bandDecay(ir, 8000.0, rate);
            std::cout << "| " << dampName(law) << " | " << fixed(10.0 * damp, 1) << " | " << secondsText(a) << " | "
                      << secondsText(bandDecay(ir, 1000.0, rate)) << " | " << secondsText(bandDecay(ir, 4000.0, rate))
                      << " | " << secondsText(d) << " | " << fixed(d / a, 2) << " |\n";
        }
    }

    std::cout << "\nThe one-pole ratio law on a long pass: the plate at Size 0 (0.6 s), Damp 5, unmodulated: "
                 "the loop filter's pole, T60 at 1 kHz, and the time from a 100 ms tone's end to exact zero "
                 "(flushed below 2^-50)\n\n"
                 "| Damp's law | the pole | T60 at 1 kHz | to zero |\n|---|---:|---:|---:|\n";
    for (const auto law : {rv::DampLaw::decayShelf, rv::DampLaw::decayRatio})
    {
        const rv::Settings s{
            .topology = rv::Topology::plate,
            .dampLaw = law,
            .modulated = false,
            .flushBelow = 0x1p-50f,
        };
        auto p = make(s, {.size = 0.0f, .damp = 0.5f});
        const float pole = p.loops()[0].filter.a;
        const auto ir = impulseResponse(s, {.size = 0.0f, .damp = 0.5f}, 3.0);
        constexpr std::size_t tone = 4800;
        const std::size_t n = std::size_t{60} * 48000;
        std::vector<float> x(n, 0.0f);
        const auto t = anoesis::test::sine(300.0, rate, tone, 0.9);
        std::ranges::copy(t, x.begin());
        auto q = make(s, {.size = 0.0f, .damp = 0.5f, .dryWet = 0.5f});
        const auto y = renderStereo(q, monoBuffer(x));
        std::size_t last = 0;
        for (std::size_t i = 0; i < n; ++i)
        {
            if (y.channel(0)[i] > 0.0f || y.channel(0)[i] < 0.0f)
            {
                last = i;
            }
        }
        std::cout << "| " << dampName(law) << " | " << fixed(pole, 6) << " | "
                  << secondsText(bandDecay(ir, 1000.0, rate)) << " | "
                  << (last + 1 >= n ? std::string{"> 60 s"} : fixed(static_cast<double>(last - tone) / rate, 1) + " s")
                  << " |\n";
    }
}

// --- 4: texture -------------------------------------------------------------------------------------

/// Abel and Huang's normalised echo density over a 20 ms window centred at
/// `atSeconds`: the fraction of samples beyond one standard deviation, over
/// a Gaussian's (0.3173). 1 is as dense as noise.
double echoDensity(std::span<const float> h, double atSeconds)
{
    const auto half = static_cast<std::size_t>(0.01 * rate);
    const auto centre = static_cast<std::size_t>(atSeconds * rate);
    const std::size_t from = centre > half ? centre - half : 0;
    const std::size_t to = std::min(h.size(), centre + half);
    double sum = 0.0;
    for (std::size_t i = from; i < to; ++i)
    {
        sum += static_cast<double>(h[i]) * h[i];
    }
    const double sigma = std::sqrt(sum / static_cast<double>(to - from));
    std::size_t outside = 0;
    for (std::size_t i = from; i < to; ++i)
    {
        outside += std::fabs(h[i]) > sigma ? 1U : 0U;
    }
    // erfc(1 / sqrt 2): a Gaussian's share beyond one standard deviation.
    const double gaussian = std::erfc(1.0 / std::numbers::sqrt2);
    return (static_cast<double>(outside) / static_cast<double>(to - from)) / gaussian;
}

/// The colouration: the late tail (0.2-0.9 s), its decay taken out at the
/// known T60, as a 32768-point spectrum; the standard deviation (dB) of its
/// fine structure about a third-octave smoothing, 200 Hz-8 kHz, and the
/// share of bins more than 10 dB above it. Gaussian noise: 5.6 dB, 0.0%.
std::pair<double, double> colouration(std::span<const float> h, double t60)
{
    constexpr std::size_t n = 32768;
    const auto from = static_cast<std::size_t>(0.2 * rate);
    std::vector<double> seg(n, 0.0);
    for (std::size_t i = 0; i < n && from + i < h.size(); ++i)
    {
        const double t = static_cast<double>(from + i) / rate;
        const double w = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / (n - 1)));
        seg[i] = w * h[from + i] * std::pow(10.0, 3.0 * t / t60);
    }
    const auto spectrum = anoesis::test::realFft(seg);
    std::vector<double> db(spectrum.size());
    for (std::size_t k = 0; k < db.size(); ++k)
    {
        db[k] = 10.0 * std::log10(std::norm(spectrum[k]) + 1e-300);
    }
    const double binHz = rate / static_cast<double>(n);
    std::vector<double> power(db.size());
    for (std::size_t k = 0; k < db.size(); ++k)
    {
        power[k] = std::norm(spectrum[k]);
    }
    double sum = 0.0;
    double sumSq = 0.0;
    std::size_t count = 0;
    std::size_t peaks = 0;
    for (std::size_t k = 1; k < db.size(); ++k)
    {
        const double hz = static_cast<double>(k) * binHz;
        if (hz < 200.0 || hz > 8000.0)
        {
            continue;
        }
        const auto lo = static_cast<std::size_t>(hz / std::pow(2.0, 1.0 / 6.0) / binHz);
        const auto hi = std::min(power.size() - 1, static_cast<std::size_t>(hz * std::pow(2.0, 1.0 / 6.0) / binHz));
        double mean = 0.0;
        for (std::size_t j = lo; j <= hi; ++j)
        {
            mean += power[j];
        }
        mean /= static_cast<double>(hi - lo + 1);
        const double d = db[k] - (10.0 * std::log10(mean));
        sum += d;
        sumSq += d * d;
        peaks += d > 10.0 ? 1 : 0;
        ++count;
    }
    const double m = sum / static_cast<double>(count);
    return {std::sqrt((sumSq / static_cast<double>(count)) - (m * m)),
            100.0 * static_cast<double>(peaks) / static_cast<double>(count)};
}

void reportTexture()
{
    std::cout << "\n### 4. The tail's texture: the onset (the first sample within 40 dB of the response's peak, "
                 "ms), the echo density (Abel and Huang's, 1 as dense as noise) at four times, the time it first "
                 "reaches 0.9, and the colouration of the late tail (its fine spectrum's spread about a "
                 "third-octave smoothing; Gaussian noise 5.6 dB and 0%). Size 5, Damp 0, PreDelay 0, 48 kHz, the "
                 "left channel\n\n"
                 "| Topology | Modulated | onset, ms | 10 ms | 50 ms | 100 ms | 200 ms | dense by | spread, dB | "
                 "bins > 10 dB |\n|---|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    const rv::Settings defaults;
    const double t60 = rv::decaySecondsFor(defaults, 0.5f);
    for (const auto topology : topologies)
    {
        for (const bool modulated : {false, true})
        {
            if (topology == rv::Topology::combs && modulated)
            {
                continue;
            }
            const rv::Settings s{.topology = topology, .modulated = modulated};
            const auto ir = impulseResponse(s, {.size = 0.5f}, 1.2);
            const auto h = ir.channel(0);
            float peak = 0.0f;
            for (const float v : h)
            {
                peak = std::max(peak, std::fabs(v));
            }
            std::size_t onset = 0;
            while (onset < h.size() && std::fabs(h[onset]) < 0.01f * peak)
            {
                ++onset;
            }
            std::string denseBy = "> 300 ms";
            for (std::size_t ms = 1; ms <= 300; ++ms)
            {
                if (echoDensity(h, static_cast<double>(ms) * 0.001) >= 0.9)
                {
                    denseBy = std::to_string(ms) + " ms";
                    break;
                }
            }
            const auto [spread, share] = colouration(h, t60);
            std::cout << "| " << topologyName(topology) << " | " << modulationName(topology, modulated) << " | "
                      << fixed(1000.0 * static_cast<double>(onset) / rate, 1) << " |";
            for (const double t : {0.01, 0.05, 0.1, 0.2})
            {
                std::cout << " " << fixed(echoDensity(h, t), 2) << " |";
            }
            std::cout << " " << denseBy << " | " << fixed(spread, 1) << " | " << fixed(share, 2) << "% |\n";
        }
    }
}

// --- 5: the level -----------------------------------------------------------------------------------

void reportLevel()
{
    std::cout << "\n### 5. The level: the wet's steady power on white noise (its impulse response's energy) and "
                 "its onset (the energy in the first 80 ms), dB re the input, per channel, Damp 0, 48 kHz\n\n"
                 "| Topology | Level | steady: Size 0 | 5 | 10 | onset: Size 0 | 5 | 10 |\n"
                 "|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto topology : topologies)
    {
        for (const auto level : {rv::Level::power, rv::Level::half, rv::Level::none})
        {
            const rv::Settings s{.topology = topology, .level = level};
            std::array<double, 3> steady{};
            std::array<double, 3> onset{};
            std::size_t k = 0;
            for (const float size : {0.0f, 0.5f, 1.0f})
            {
                const double seconds = std::min(30.0, rv::decaySecondsFor(s, size) + 0.5);
                const auto e = energyOf(impulseResponse(s, {.size = size}, seconds));
                double total = 0.0;
                double early = 0.0;
                for (std::size_t i = 0; i < e.size(); ++i)
                {
                    total += e[i];
                    early += i < static_cast<std::size_t>(0.08 * rate) ? e[i] : 0.0;
                }
                steady[k] = powerDb(total / 2.0);
                onset[k] = powerDb(early / 2.0);
                ++k;
            }
            std::cout << "| " << topologyName(topology) << " | " << levelName(level) << " |";
            for (const double v : steady)
            {
                std::cout << " " << fixed(v, 1) << " |";
            }
            for (const double v : onset)
            {
                std::cout << " " << fixed(v, 1) << " |";
            }
            std::cout << "\n";
        }
    }
}

// --- 6, 7: stereo and the mix -----------------------------------------------------------------------

double correlation(const Buffer& b, std::size_t from, std::size_t to)
{
    double lr = 0.0;
    double ll = 0.0;
    double rr = 0.0;
    for (std::size_t i = from; i < to; ++i)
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
    std::cout << "\n### 6. Stereo: the wet tail's L/R correlation (50-500 ms after an impulse on both channels) "
                 "at three Widths; for an impulse on the left alone, the wet's right channel re its left; and for "
                 "an impulse in anti-phase (L = 1, R = -1), the wet's energy re an impulse on both (dB). Size 5, "
                 "Damp 0, 48 kHz\n\n"
                 "| Topology | Input | Width 0 | 50% | 100% | left alone: R re L | anti-phase |\n"
                 "|---|---|---:|---:|---:|---:|---:|\n";
    const auto from = static_cast<std::size_t>(0.05 * rate);
    const auto to = static_cast<std::size_t>(0.5 * rate);
    for (const auto topology : topologies)
    {
        for (const auto input : {rv::Input::stereo, rv::Input::mono})
        {
            if (topology == rv::Topology::plate && input == rv::Input::mono)
            {
                continue;
            }
            const rv::Settings s{.topology = topology, .input = input};
            std::cout << "| " << topologyName(topology) << " | " << inputName(topology, input) << " |";
            for (const float w : {0.0f, 0.5f, 1.0f})
            {
                std::cout << " " << fixed(correlation(impulseResponse(s, {.size = 0.5f, .width = w}, 0.6), from, to), 2)
                          << " |";
            }
            auto p = make(s, {.size = 0.5f});
            Buffer b{2, static_cast<std::size_t>(1.5 * rate)};
            b.channel(0)[0] = 1.0f;
            const auto y = renderStereo(p, std::move(b));
            double l = 0.0;
            double r = 0.0;
            for (std::size_t i = 0; i < y.numSamples(); ++i)
            {
                l += static_cast<double>(y.channel(0)[i]) * y.channel(0)[i];
                r += static_cast<double>(y.channel(1)[i]) * y.channel(1)[i];
            }
            std::cout << " " << fixed(powerDb(r / l), 1) << " |";
            const auto energy = [&](float right)
            {
                auto q = make(s, {.size = 0.5f});
                Buffer a{2, static_cast<std::size_t>(1.5 * rate)};
                a.channel(0)[0] = 1.0f;
                a.channel(1)[0] = right;
                const auto out = renderStereo(q, std::move(a));
                double sum = 0.0;
                for (const double v : energyOf(out))
                {
                    sum += v;
                }
                return sum;
            };
            std::cout << " " << dbText(powerDb(energy(-1.0f) / energy(1.0f))) << " |\n";
        }
    }
}

void reportMix()
{
    std::cout << "\n### 7. Dry/Wet: the dry's and the wet's gains and the output's power on white noise, dB re "
                 "the input (the FDN, Size 5, Damp 0, the wet's power measured)\n\n"
                 "| Law | Dry/Wet | dry | wet | output |\n|---|---:|---:|---:|---:|\n";
    const rv::Settings defaults;
    const auto e = energyOf(impulseResponse(defaults, {.size = 0.5f}, 3.0));
    double wetPower = 0.0;
    for (const double v : e)
    {
        wetPower += v;
    }
    wetPower /= 2.0;
    for (const auto law : {rv::MixLaw::linear, rv::MixLaw::equalPower})
    {
        for (const double w : {0.25, 0.5, 0.75})
        {
            const double d = law == rv::MixLaw::linear ? 1.0 - w : std::sin(0.5 * std::numbers::pi * (1.0 - w));
            const double g = law == rv::MixLaw::linear ? w : std::sin(0.5 * std::numbers::pi * w);
            std::cout << "| " << (law == rv::MixLaw::linear ? "linear" : "equal power") << " | " << fixed(100.0 * w, 0)
                      << "% | " << fixed(20.0 * std::log10(d), 1) << " | " << fixed(20.0 * std::log10(g), 1) << " | "
                      << fixed(powerDb((d * d) + (g * g * wetPower)), 1) << " |\n";
        }
    }
}

// --- 8, 9: steps and the switch ---------------------------------------------------------------------

template <typename Before, typename Change>
Buffer renderAround(rv::Reverb& p, const std::vector<float>& x, std::size_t at, Before before, Change change)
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

void apply(rv::Reverb& q, const Knobs& a)
{
    q.setSize(a.size);
    q.setDamp(a.damp);
    q.setPredelay(a.predelayMs);
    q.setWidth(a.width);
    q.setDryWet(a.dryWet);
}

double stepClick(const rv::Settings& s, const Knobs& before, const Knobs& after, const std::vector<float>& x,
                 std::size_t at)
{
    const auto none = [](rv::Reverb&) {};
    auto steadyBefore = make(s, before);
    const auto from = renderAround(steadyBefore, x, at, none, none);
    auto steadyAfter = make(s, after);
    const auto to = renderAround(steadyAfter, x, at, none, none);
    auto p = make(s, before);
    const auto y = renderAround(p, x, at, none, [&](rv::Reverb& q) { apply(q, after); });
    return transitionClickDb(y, from, to, at);
}

void reportSteps()
{
    const auto n = static_cast<std::size_t>(2.2 * rate);
    const auto at = static_cast<std::size_t>(1.6 * rate);
    const auto x = softSine(n);
    const Knobs base{.size = 0.2f, .damp = 0.2f, .predelayMs = 50.0f, .dryWet = 0.5f};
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
        {.name = "Size 2 -> 8", .after = with([](Knobs& k) { k.size = 0.8f; })},
        {.name = "Damp 2 -> 10", .after = with([](Knobs& k) { k.damp = 1.0f; })},
        {.name = "Width 100 -> 0%", .after = with([](Knobs& k) { k.width = 0.0f; })},
        {.name = "Dry/Wet 50 -> 100%", .after = with([](Knobs& k) { k.dryWet = 1.0f; })},
    };
    std::cout << "\n### 8. A knob step at a sample: the click (energy above 1 kHz re a unit step, dB; a 220 Hz "
                 "sine at -6 dBFS faded in, the step at 1.6 s; the FDN, Size 2, Damp 2, PreDelay 50 ms, Dry/Wet "
                 "50%)\n\n"
                 "| Step | stepped | 10 ms ramp, the loops on the 32-sample grid | 10 ms ramp, the loops every host "
                 "sample |\n|---|---:|---:|---:|\n";
    const rv::Settings defaults;
    for (const auto& step : steps)
    {
        std::cout << "| " << step.name << " | " << dbText(stepClick({.rampSeconds = 0.0f}, base, step.after, x, at))
                  << " | " << dbText(stepClick(defaults, base, step.after, x, at)) << " | "
                  << dbText(stepClick({.loopUpdate = rv::LoopUpdate::hostSample}, base, step.after, x, at)) << " |\n";
    }

    std::cout << "\nPreDelay's changes, which move the read position: the click, and for a ramp the read's "
                 "speed re real time while it moves (1 plays at pitch, 0 stands still, below 0 runs "
                 "backwards)\n\n"
                 "| Step | stepped | 10 ms crossfade of taps | 10 ms ramp | 100 ms ramp |\n|---|---:|---:|---:|---:|\n";
    struct Move
    {
        const char* name;
        float toMs;
    };
    for (const auto& move : {
             Move{.name = "PreDelay 50 -> 190 ms", .toMs = 190.0f},
             Move{.name = "PreDelay 50 -> 55 ms", .toMs = 55.0f},
             Move{.name = "PreDelay 50 -> 2 ms", .toMs = 2.0f},
         })
    {
        const auto after = with([&](Knobs& k) { k.predelayMs = move.toMs; });
        const double moved = static_cast<double>(move.toMs) - 50.0;
        std::cout << "| " << move.name << " | "
                  << dbText(stepClick({.predelayChange = rv::PredelayChange::ramp, .predelayRampSeconds = 0.0f}, base,
                                      after, x, at))
                  << " | " << dbText(stepClick({.predelayChange = rv::PredelayChange::crossfade}, base, after, x, at))
                  << " |";
        for (const float ramp : {0.01f, 0.1f})
        {
            std::cout << " "
                      << dbText(stepClick({.predelayChange = rv::PredelayChange::ramp, .predelayRampSeconds = ramp},
                                          base, after, x, at))
                      << " (" << fixed(1.0 - (moved * 0.001 / ramp), 2) << ") |";
        }
        std::cout << "\n";
    }
}

void reportSwitch()
{
    const auto n = static_cast<std::size_t>(2.2 * rate);
    const auto at = static_cast<std::size_t>(1.6 * rate);
    const auto x = softSine(n);
    const auto none = [](rv::Reverb&) {};
    const auto off = [](rv::Reverb& p)
    {
        p.setEnabled(false);
    };
    const auto startOff = [](rv::Reverb& p)
    {
        p.setEnabledImmediately(false);
    };
    const auto on = [](rv::Reverb& p)
    {
        p.setEnabled(true);
    };
    const auto dry = monoBuffer(x);
    std::cout << "\n### 9. The switch at a sample: the click (energy above 1 kHz re a unit step, dB; the sine as in "
                 "table 8; Size 5, Damp 2, Dry/Wet 50%), against a 50 ms crossfade to or from the reverb running "
                 "all along\n\n"
                 "| Topology | Switching | The reverb's input | on -> off | off -> on |\n|---|---|---|---:|---:|\n";
    struct Way
    {
        const char* name;
        rv::Switching switching;
        bool fadeWrites;
    };
    for (const auto topology : topologies)
    {
        for (const auto& way : {
                 Way{.name = "skip", .switching = rv::Switching::skip, .fadeWrites = false},
                 Way{.name = "10 ms crossfade", .switching = rv::Switching::crossfade, .fadeWrites = false},
                 Way{.name = "10 ms crossfade", .switching = rv::Switching::crossfade, .fadeWrites = true},
             })
        {
            const rv::Settings s{.topology = topology, .switching = way.switching, .fadeWrites = way.fadeWrites};
            const Knobs k{.size = 0.5f, .damp = 0.2f, .dryWet = 0.5f};
            auto steadyOn = make(s, k);
            const auto onOut = renderAround(steadyOn, x, at, none, none);
            auto down = make(s, k);
            const auto yDown = renderAround(down, x, at, none, off);
            auto up = make(s, k);
            const auto yUp = renderAround(up, x, at, startOff, on);
            std::cout << "| " << topologyName(topology) << " | " << way.name << " | "
                      << (way.fadeWrites ? "faded in" : "as it is") << " | "
                      << dbText(transitionClickDb(yDown, onOut, dry, at)) << " | "
                      << dbText(transitionClickDb(yUp, dry, onOut, at)) << " |\n";
        }
    }
}

// --- 10: silence ------------------------------------------------------------------------------------

void reportSilence()
{
    constexpr std::size_t tone = 4800;
    std::cout << "\n### 10. Silence: the time from a 100 ms tone's end (300 Hz at -1 dBFS) to -120 dB re the tone "
                 "and to exact zero out, s, and the subnormal outputs on the way (no FTZ; Damp 5, Dry/Wet 50%)\n\n"
                 "| Topology | Size | Flushed below | -120 dB | exact zero | subnormal outputs |\n"
                 "|---|---:|---|---:|---:|---:|\n";
    for (const auto topology : topologies)
    {
        for (const float size : {0.0f, 0.5f})
        {
            const double seconds = size > 0.0f ? 45.0 : 12.0;
            const auto n = static_cast<std::size_t>(seconds * rate) + tone;
            std::vector<float> x(n, 0.0f);
            const auto s = anoesis::test::sine(300.0, rate, tone, 0.9);
            std::ranges::copy(s, x.begin());
            struct Flush
            {
                const char* name;
                float below;
            };
            for (const auto& flush : {
                     Flush{.name = "FLT_MIN", .below = std::numeric_limits<float>::min()},
                     Flush{.name = "2^-50 (-301 dB)", .below = 0x1p-50f},
                     Flush{.name = "2^-30 (-181 dB)", .below = 0x1p-30f},
                     Flush{.name = "never", .below = 0.0f},
                 })
            {
                auto p = make({.topology = topology, .flushBelow = flush.below},
                              {.size = size, .damp = 0.5f, .dryWet = 0.5f});
                const auto y = renderStereo(p, monoBuffer(x));
                std::size_t last = 0;
                std::size_t loud = 0;
                std::size_t subnormals = 0;
                for (std::size_t i = tone; i < n; ++i)
                {
                    for (std::size_t c = 0; c < 2; ++c)
                    {
                        const float v = y.channel(c)[i];
                        if (v > 0.0f || v < 0.0f)
                        {
                            last = i;
                            subnormals += std::fpclassify(v) == FP_SUBNORMAL ? 1U : 0U;
                        }
                        loud = std::fabs(v) > 0.9e-6f ? i : loud;
                    }
                }
                const auto text = [&](std::size_t i)
                {
                    return i + 1 >= n ? "> " + fixed(seconds, 0) : fixed(static_cast<double>(i + 1 - tone) / rate, 2);
                };
                std::cout << "| " << topologyName(topology) << " | " << fixed(10.0 * size, 0) << " | " << flush.name
                          << " | " << text(loud) << " | " << text(last) << " | " << subnormals << " |\n";
            }
        }
    }
}

} // namespace

TEST_CASE("Reverb report: the stage-1 candidates", "[.][reverb-report]")
{
    std::cout << "\n## The reverb's stage-1 candidates (docs/dsp/reverb.md)\n";
    reportSize();
    reportRate();
    reportDamp();
    reportTexture();
    reportLevel();
    reportStereo();
    reportMix();
    reportSteps();
    reportSwitch();
    reportSilence();
    SUCCEED();
}
