// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The EQ report (M1.7 task 4, stage 1; docs/dsp/eq.md): measures the
// candidates in eq_candidates.hpp and prints the doc's tables.
//
//  1. The shapes: the bass shelf against the knob, by mode, shape and what
//     the frequency means.
//  2. The treble near Nyquist: each map against the analog design.
//  3. The normalizations: the response's peak, the loudness change on pink
//     noise and on a saw, and a full-scale saw's largest sample.
//  4. The peak law's grid: its error over random settings.
//  5. A knob step: the click, stepped or ramped.
//  6. The mode change and the switch: the click at a toggle.
//  7. Silence: the time to exact zero, the states flushed or not.
//
// Hidden from the default run; run it in an optimised build (about 20 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[eq-report]"
//
// CPU: the "[eq]" benchmarks (tools/bench.sh "[eq]").

#include "../filters/filter_control_support.hpp"
#include "eq_candidates.hpp"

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
#include <utility>
#include <vector>

namespace eq = anoesis::test::eq;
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

std::string signedText(double db, int digits = 2)
{
    const auto t = fixed(db, digits);
    return db >= 0.0 ? "+" + t : t;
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

struct Knobs
{
    float bass = 0.0f;
    float bassHz = 110.0f;
    float treble = 0.0f;
    float trebleHz = 3520.0f;
    bool twoPole = false;
};

eq::Equalizer make(const eq::Settings& settings, const Knobs& k, float sampleRate = rate)
{
    eq::Equalizer e{settings};
    e.setBassImmediately(k.bass);
    e.setBassFrequencyImmediately(k.bassHz);
    e.setTrebleImmediately(k.treble);
    e.setTrebleFrequencyImmediately(k.trebleHz);
    e.setTwoPoleImmediately(k.twoPole);
    e.prepare({.sampleRate = sampleRate, .maxBlockSize = hostBlock, .numChannels = 2});
    return e;
}

/// The candidate's response, from its closed form (the processor's, to
/// 0.009 dB from 20 Hz: eq_candidates_test.cpp) evaluated in double, with the
/// processor's own coefficients and normalization gain.
class Response
{
public:
    Response(const eq::Settings& settings, const Knobs& k, float sampleRate = rate)
        : s(settings),
          fs(sampleRate),
          bass(eq::bandFor(s, k.twoPole, eq::Side::bass, eq::gainFor(k.bass), k.bassHz, sampleRate)),
          treble(eq::bandFor(s, k.twoPole, eq::Side::treble, eq::gainFor(k.treble), k.trebleHz, sampleRate)),
          norm(eq::normalizationFor(s, bass, treble, eq::gridsFor(sampleRate)))
    {
    }

    [[nodiscard]] std::complex<double> at(double hz) const
    {
        const double w = 2.0 * std::numbers::pi * hz / fs;
        const std::complex<double> z1 = std::polar(1.0, -w);
        const std::complex<double> z2 = z1 * z1;
        return static_cast<double>(norm) * eq::bandResponse(s, bass, z1, z2) * eq::bandResponse(s, treble, z1, z2);
    }

    [[nodiscard]] double db(double hz) const
    {
        return 20.0 * std::log10(std::abs(at(hz)));
    }

    /// The largest gain from DC to Nyquist, dB.
    [[nodiscard]] double peakDb() const
    {
        double most = db(0.0);
        for (const double hz : logSweep(1.0, 0.5 * fs, 1.002))
        {
            most = std::max(most, db(hz));
        }
        return std::max(most, db(0.5 * fs));
    }

private:
    eq::Settings s;
    double fs;
    eq::Band bass;
    eq::Band treble;
    float norm;
};

/// The analog design, unnormalized: the same band forms in s, the cutoff the
/// knob's frequency over (bass) or times (treble) the ratio.
double analogGainDb(const eq::Settings& s, const Knobs& k, double hz)
{
    const std::complex<double> jw{0.0, 2.0 * std::numbers::pi * hz};
    const auto band = [&](eq::Side side, float db, float knobHz)
    {
        const double g = eq::gainFor(db);
        const double ratio = eq::cutoffRatio(s.meaning, k.twoPole, static_cast<float>(g));
        const double wc = 2.0 * std::numbers::pi * (side == eq::Side::bass ? knobHz / ratio : knobHz * ratio);
        if (!k.twoPole || s.twoPoleShape == eq::Shape::cascade)
        {
            const double gs = k.twoPole ? std::sqrt(g) : g;
            const auto lp = wc / (jw + wc);
            const auto h = side == eq::Side::bass ? 1.0 + ((gs - 1.0) * lp) : 1.0 + ((gs - 1.0) * (1.0 - lp));
            return k.twoPole ? h * h : h;
        }
        const double kk = 2.0 * static_cast<double>(eq::twoPoleDamping);
        const auto d = (jw * jw) + (kk * wc * jw) + (wc * wc);
        const auto lp = wc * wc / d;
        const auto bp = wc * jw / d;
        const auto hp = jw * jw / d;
        const double bpMix = s.twoPoleShape == eq::Shape::shelf ? kk * (std::sqrt(g) - 1.0) : 0.0;
        return side == eq::Side::bass ? 1.0 + ((g - 1.0) * lp) + (bpMix * bp) : 1.0 + ((g - 1.0) * hp) + (bpMix * bp);
    };
    const auto h = band(eq::Side::bass, k.bass, k.bassHz) * band(eq::Side::treble, k.treble, k.trebleHz);
    return 20.0 * std::log10(std::abs(h));
}

const char* meaningName(eq::Meaning m)
{
    switch (m)
    {
    case eq::Meaning::corner:
        return "corner";
    case eq::Meaning::midpoint:
        return "midpoint";
    case eq::Meaning::outerEnd:
        return "outer end";
    }
    return "";
}

const char* mapName(eq::Map m)
{
    switch (m)
    {
    case eq::Map::bilinear:
        return "bilinear";
    case eq::Map::unwarped:
        return "unwarped";
    case eq::Map::exponential:
        return "exponential";
    case eq::Map::matched:
        return "matched";
    }
    return "";
}

const char* lawName(eq::Normalization n)
{
    switch (n)
    {
    case eq::Normalization::none:
        return "none";
    case eq::Normalization::each:
        return "each";
    case eq::Normalization::larger:
        return "larger";
    case eq::Normalization::peak:
        return "peak";
    case eq::Normalization::loudness:
        return "loudness";
    }
    return "";
}

constexpr std::array laws{
    eq::Normalization::none, eq::Normalization::each,     eq::Normalization::larger,
    eq::Normalization::peak, eq::Normalization::loudness,
};

// --- 1: the shapes --------------------------------------------------------------------------------

struct ShapeRow
{
    bool two;
    eq::Shape shape;
    const char* modeName;
    const char* shapeName;
};

constexpr std::array shapeRows{
    ShapeRow{.two = false, .shape = eq::Shape::shelf, .modeName = "1-pole", .shapeName = "—"},
    ShapeRow{.two = true, .shape = eq::Shape::shelf, .modeName = "2-pole", .shapeName = "shelf"},
    ShapeRow{.two = true, .shape = eq::Shape::cascade, .modeName = "2-pole", .shapeName = "cascade"},
    ShapeRow{.two = true, .shape = eq::Shape::added, .modeName = "2-pole", .shapeName = "band added"},
};

void reportShapes()
{
    std::cout << "\n### 1. The bass shelf against the knob (Bass +15 dB, BassFreq 110 Hz, no normalization, "
                 "48 kHz, the matched map (the SVF shapes bilinear); gain in dB; the largest drop over an octave; the "
                 "lowest gain anywhere)\n\n"
                 "| Mode | Shape | The frequency | 27.5 Hz | 55 Hz | 110 Hz | 220 Hz | 440 Hz | 880 Hz | 1760 Hz "
                 "| steepest, dB/oct | lowest |\n|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    for (const auto& row : shapeRows)
    {
        for (const auto meaning : {eq::Meaning::corner, eq::Meaning::midpoint, eq::Meaning::outerEnd})
        {
            const eq::Settings s{
                .twoPoleShape = row.shape,
                .meaning = meaning,
                .normalization = eq::Normalization::none,
            };
            const Response r{s, {.bass = 15.0f, .bassHz = 110.0f, .twoPole = row.two}};
            std::cout << "| " << row.modeName << " | " << row.shapeName << " | " << meaningName(meaning) << " |";
            for (const double hz : {27.5, 55.0, 110.0, 220.0, 440.0, 880.0, 1760.0})
            {
                std::cout << " " << fixed(r.db(hz), 1) << " |";
            }
            double steepest = 0.0;
            double lowest = 100.0;
            for (const double hz : logSweep(5.0, 20000.0, 1.01))
            {
                steepest = std::max(steepest, r.db(hz) - r.db(2.0 * hz));
                lowest = std::min(lowest, r.db(hz));
            }
            std::cout << " " << fixed(steepest, 1) << " | " << fixed(lowest, 2) << " |\n";
        }
    }
}

// --- 2: the treble near Nyquist ----------------------------------------------------------------------

void reportNyquist()
{
    std::cout << "\n### 2. The treble near Nyquist: the digital gain less the analog design's, dB (Treble +15 dB, "
                 "the corner, no normalization; the analog design's own gain in the first rows of each mode)\n\n"
                 "| Mode | Map | Rate | TrebleFreq | 5 kHz | 10 kHz | 15 kHz | 20 kHz |\n"
                 "|---|---|---|---:|---:|---:|---:|---:|\n";
    const std::array trebleHz{5000.0f, 14080.0f, 28160.0f};
    struct ModeRow
    {
        const char* name;
        bool two;
        eq::Shape shape;
        std::vector<eq::Map> maps;
    };
    const std::vector<ModeRow> modes{
        {
            .name = "1-pole",
            .two = false,
            .shape = eq::Shape::shelf,
            .maps = {eq::Map::bilinear, eq::Map::unwarped, eq::Map::exponential, eq::Map::matched},
        },
        {
            .name = "2-pole shelf",
            .two = true,
            .shape = eq::Shape::shelf,
            .maps = {eq::Map::bilinear, eq::Map::unwarped},
        },
        {
            .name = "2-pole cascade",
            .two = true,
            .shape = eq::Shape::cascade,
            .maps = {eq::Map::bilinear, eq::Map::matched},
        },
    };
    for (const auto& mode : modes)
    {
        for (const float f : trebleHz)
        {
            const Knobs k{.treble = 15.0f, .trebleHz = f, .twoPole = mode.two};
            std::cout << "| " << mode.name << " | **analog** | — | " << fixed(f / 1000.0f, 2) << " kHz |";
            for (const double hz : {5000.0, 10000.0, 15000.0, 20000.0})
            {
                std::cout << " " << fixed(analogGainDb({.twoPoleShape = mode.shape}, k, hz), 2) << " |";
            }
            std::cout << "\n";
        }
        for (const auto map : mode.maps)
        {
            for (const float fs : {44100.0f, 96000.0f})
            {
                for (const float f : trebleHz)
                {
                    const eq::Settings s{
                        .twoPoleShape = mode.shape,
                        .map = map,
                        .normalization = eq::Normalization::none,
                    };
                    const Knobs k{.treble = 15.0f, .trebleHz = f, .twoPole = mode.two};
                    const Response r{s, k, fs};
                    std::cout << "| " << mode.name << " | " << mapName(map) << " | " << fixed(fs / 1000.0f, 1)
                              << " kHz | " << fixed(f / 1000.0f, 2) << " kHz |";
                    for (const double hz : {5000.0, 10000.0, 15000.0, 20000.0})
                    {
                        std::cout << " " << signedText(r.db(hz) - analogGainDb(s, k, hz)) << " |";
                    }
                    std::cout << "\n";
                }
            }
        }
    }
    std::cout << "\nThe worst deviation from the analog design, dB, 20 Hz-20 kHz, over Bass and Treble +15 dB with "
                 "every BassFreq and TrebleFreq (13 each), the corner:\n\n"
                 "| Mode | Map | 44.1 kHz | 48 kHz | 96 kHz |\n|---|---|---:|---:|---:|\n";
    for (const auto& mode : modes)
    {
        for (const auto map : mode.maps)
        {
            std::cout << "| " << mode.name << " | " << mapName(map) << " |";
            for (const float fs : {44100.0f, 48000.0f, 96000.0f})
            {
                double worst = 0.0;
                for (int i = 0; i <= 12; ++i)
                {
                    const float v = static_cast<float>(i) / 12.0f;
                    const eq::Settings s{
                        .twoPoleShape = mode.shape,
                        .map = map,
                        .normalization = eq::Normalization::none,
                    };
                    const Knobs k{
                        .bass = 15.0f,
                        .bassHz = eq::bassHzFor(v),
                        .treble = 15.0f,
                        .trebleHz = eq::trebleHzFor(v),
                        .twoPole = mode.two,
                    };
                    const Response r{s, k, fs};
                    for (const double hz : logSweep(20.0, 20000.0, 1.02))
                    {
                        const double d = r.db(hz) - analogGainDb(s, k, hz);
                        worst = std::fabs(d) > std::fabs(worst) ? d : worst;
                    }
                }
                std::cout << " " << signedText(worst) << " |";
            }
            std::cout << "\n";
        }
    }
}

// --- 3, 4: the normalizations -----------------------------------------------------------------------

/// The K-weighted loudness change of pink noise (20 Hz-20 kHz), in dB.
double pinkLoudnessDb(const Response& r)
{
    double through = 0.0;
    double plain = 0.0;
    for (const double hz : logSweep(20.0, 20000.0, 1.002))
    {
        const double kw = eq::kWeightingPower(hz);
        through += kw * std::norm(r.at(hz));
        plain += kw;
    }
    return 10.0 * std::log10(through / plain);
}

/// The K-weighted loudness change of a 110 Hz saw (harmonics 1/n), in dB.
double sawLoudnessDb(const Response& r)
{
    double through = 0.0;
    double plain = 0.0;
    for (int n = 1; 110.0 * n < 20000.0; ++n)
    {
        const double hz = 110.0 * n;
        const double kw = eq::kWeightingPower(hz) / (static_cast<double>(n) * n);
        through += kw * std::norm(r.at(hz));
        plain += kw;
    }
    return 10.0 * std::log10(through / plain);
}

std::vector<float> saw(double hz, double amplitude, std::size_t n)
{
    std::vector<float> x(n);
    double phase = 0.0;
    for (auto& v : x)
    {
        v = static_cast<float>(amplitude * ((2.0 * phase) - 1.0));
        phase += hz / static_cast<double>(rate);
        phase -= std::floor(phase);
    }
    return x;
}

/// A full-scale 110 Hz saw's largest output sample after 0.5 s, in dBFS.
double sawPeakDbfs(const eq::Settings& s, const Knobs& k)
{
    auto e = make(s, k);
    Buffer b{2, 48000};
    const auto x = saw(110.0, 1.0, 48000);
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    anoesis::dsp::processInChunks(e, b.block(), hostBlock);
    float most = 0.0f;
    for (std::size_t i = 24000; i < 48000; ++i)
    {
        most = std::max(most, std::fabs(b.channel(0)[i]));
    }
    return 20.0 * std::log10(static_cast<double>(most));
}

void reportNormalizations()
{
    struct Row
    {
        const char* name;
        Knobs knobs;
        eq::Shape shape = eq::Shape::shelf;
    };
    const std::vector<Row> rows{
        {.name = "Bass +15 dB at 110 Hz", .knobs = {.bass = 15.0f}},
        {.name = "Bass +6 dB at 110 Hz", .knobs = {.bass = 6.0f}},
        {.name = "Treble +15 dB at 3.52 kHz", .knobs = {.treble = 15.0f}},
        {.name = "Treble +15 dB at 14.08 kHz", .knobs = {.treble = 15.0f, .trebleHz = 14080.0f}},
        {.name = "both +15 dB, 110 Hz and 3.52 kHz", .knobs = {.bass = 15.0f, .treble = 15.0f}},
        {
            .name = "both +15 dB, overlapping: 880 and 440 Hz",
            .knobs = {.bass = 15.0f, .bassHz = 880.0f, .treble = 15.0f, .trebleHz = 440.0f},
        },
        {
            .name = "2-pole shelf, both +15 dB, 110 Hz and 3.52 kHz",
            .knobs = {.bass = 15.0f, .treble = 15.0f, .twoPole = true},
        },
        {
            .name = "2-pole band added, Bass +15 dB at 110 Hz",
            .knobs = {.bass = 15.0f, .twoPole = true},
            .shape = eq::Shape::added,
        },
    };
    const auto table = [&](const char* title, auto metric)
    {
        std::cout << title << "\n\n| Setting |";
        for (const auto law : laws)
        {
            std::cout << " " << lawName(law) << " |";
        }
        std::cout << "\n|---|";
        for (std::size_t i = 0; i < laws.size(); ++i)
        {
            std::cout << "---:|";
        }
        std::cout << "\n";
        for (const auto& row : rows)
        {
            std::cout << "| " << row.name << " |";
            for (const auto law : laws)
            {
                std::cout << " " << signedText(metric({.twoPoleShape = row.shape, .normalization = law}, row.knobs), 1)
                          << " |";
            }
            std::cout << "\n";
        }
    };
    table("\n### 3a. The response's largest gain, dB (1-pole unless noted, the corner, the matched map, 48 kHz)",
          [](const eq::Settings& s, const Knobs& k) { return Response{s, k}.peakDb(); });
    table("\n### 3b. The loudness change on pink noise, dB (K-weighted, BS.1770, 20 Hz-20 kHz)",
          [](const eq::Settings& s, const Knobs& k) { return pinkLoudnessDb(Response{s, k}); });
    table("\n### 3c. The loudness change on a 110 Hz saw, dB (K-weighted)",
          [](const eq::Settings& s, const Knobs& k) { return sawLoudnessDb(Response{s, k}); });
    table("\n### 3d. A full-scale 110 Hz saw's largest output sample, dBFS (the input's is 0)", sawPeakDbfs);
}

void reportGrids()
{
    std::cout << "\n### 4. The grids: the normalized response over 2000 random settings (every mode, shape, meaning "
                 "and map, 44.1-192 kHz): the peak law's largest gain, and the loudness law's pink-noise loudness, "
                 "dB\n\n"
                 "| Law | highest | lowest | median |\n|---|---:|---:|---:|\n";
    for (const auto law : {eq::Normalization::peak, eq::Normalization::loudness})
    {
        anoesis::dsp::Random random{42};
        std::vector<double> values;
        const auto u = [&]
        {
            return 0.5f * (random.nextBipolar() + 1.0f);
        };
        for (int i = 0; i < 2000; ++i)
        {
            const std::array rates{44100.0f, 48000.0f, 96000.0f, 192000.0f};
            const float fs = rates[static_cast<std::size_t>(u() * 3.999f)];
            const eq::Settings s{
                .twoPoleShape = static_cast<eq::Shape>(static_cast<int>(u() * 2.999f)),
                .meaning = static_cast<eq::Meaning>(static_cast<int>(u() * 2.999f)),
                .map = static_cast<eq::Map>(static_cast<int>(u() * 3.999f)),
                .normalization = law,
            };
            const Knobs k{
                .bass = 15.0f * u(),
                .bassHz = eq::bassHzFor(u()),
                .treble = 15.0f * u(),
                .trebleHz = eq::trebleHzFor(u()),
                .twoPole = u() < 0.5f,
            };
            const Response r{s, k, fs};
            if (law == eq::Normalization::peak)
            {
                values.push_back(r.peakDb());
                continue;
            }
            double through = 0.0;
            double plain = 0.0;
            for (const double hz : logSweep(20.0, std::min(20000.0, 0.5 * fs), 1.002))
            {
                const double kw = eq::kWeightingPower(hz);
                through += kw * std::norm(r.at(hz));
                plain += kw;
            }
            values.push_back(10.0 * std::log10(through / plain));
        }
        std::ranges::sort(values);
        std::cout << "| " << lawName(law) << " | " << signedText(values.back(), 3) << " | "
                  << signedText(values.front(), 3) << " | " << signedText(values[values.size() / 2], 3) << " |\n";
    }
}

// --- 5, 6: steps, the mode change and the switch -------------------------------------------------------

template <typename Before, typename Change>
Buffer renderAround(eq::Equalizer& e, const std::vector<float>& x, std::size_t at, Before before, Change change)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    auto const all = b.block();
    before(e);
    std::size_t from = 0;
    while (from < x.size())
    {
        if (from == at)
        {
            change(e);
        }
        const auto end = std::min({from + hostBlock, x.size(), from < at ? at : x.size()});
        e.process(all.subBlock(from, end - from));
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

void applyKnobs(eq::Equalizer& e, const Knobs& k)
{
    e.setBass(k.bass);
    e.setBassFrequency(k.bassHz);
    e.setTreble(k.treble);
    e.setTrebleFrequency(k.trebleHz);
}

void reportSteps()
{
    constexpr std::size_t n = 24576;
    constexpr std::size_t at = 16384;
    const auto x = anoesis::test::sine(220.0, rate, n, 0.5);
    const auto none = [](eq::Equalizer&) {};
    struct Step
    {
        const char* name;
        Knobs before;
        Knobs after;
    };
    const std::vector<Step> steps{
        {.name = "Bass 0 -> 15 dB", .before = {.treble = 6.0f}, .after = {.bass = 15.0f, .treble = 6.0f}},
        {.name = "Treble 0 -> 15 dB", .before = {.bass = 6.0f}, .after = {.bass = 6.0f, .treble = 15.0f}},
        {
            .name = "BassFreq 55 -> 440 Hz",
            .before = {.bass = 12.0f, .bassHz = 55.0f},
            .after = {.bass = 12.0f, .bassHz = 440.0f},
        },
        {
            .name = "TrebleFreq 1.76 -> 14.08 kHz",
            .before = {.treble = 12.0f, .trebleHz = 1760.0f},
            .after = {.treble = 12.0f, .trebleHz = 14080.0f},
        },
    };
    std::cout << "\n### 5. A knob step at a sample: the click (energy above 1 kHz re a unit step, dB; a 220 Hz sine "
                 "at -6 dBFS; the peak law)\n\n"
                 "| Step | 1-pole matched, stepped | 1-pole matched, 10 ms ramp | 1-pole bilinear, stepped | 1-pole "
                 "bilinear, 10 ms ramp "
                 "| 2-pole shelf, stepped | 2-pole shelf, 10 ms ramp | 1-pole matched, 10 ms ramp, the 32-sample grid "
                 "| 2-pole shelf, 10 ms ramp, the 32-sample grid |\n"
                 "|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    for (const auto& step : steps)
    {
        std::cout << "| " << step.name << " |";
        struct Column
        {
            bool two;
            eq::Map map;
            float ramp;
            std::size_t interval;
        };
        const std::array columns{
            Column{.two = false, .map = eq::Map::matched, .ramp = 0.0f, .interval = 1},
            Column{.two = false, .map = eq::Map::matched, .ramp = 0.01f, .interval = 1},
            Column{.two = false, .map = eq::Map::bilinear, .ramp = 0.0f, .interval = 1},
            Column{.two = false, .map = eq::Map::bilinear, .ramp = 0.01f, .interval = 1},
            Column{.two = true, .map = eq::Map::matched, .ramp = 0.0f, .interval = 1},
            Column{.two = true, .map = eq::Map::matched, .ramp = 0.01f, .interval = 1},
            Column{.two = false, .map = eq::Map::matched, .ramp = 0.01f, .interval = 32},
            Column{.two = true, .map = eq::Map::matched, .ramp = 0.01f, .interval = 32},
        };
        for (const auto& col : columns)
        {
            const bool two = col.two;
            {
                const eq::Settings s{.map = col.map, .rampSeconds = col.ramp, .normalizationInterval = col.interval};
                Knobs before = step.before;
                Knobs after = step.after;
                before.twoPole = two;
                after.twoPole = two;
                auto steadyBefore = make(s, before);
                const auto from = renderAround(steadyBefore, x, at, none, none);
                auto steadyAfter = make(s, after);
                const auto to = renderAround(steadyAfter, x, at, none, none);
                auto e = make(s, before);
                const auto y = renderAround(e, x, at, none, [&](eq::Equalizer& q) { applyKnobs(q, after); });
                std::cout << " " << dbText(transitionClickDb(y, from, to, at)) << " |";
            }
        }
        std::cout << "\n";
    }
}

void reportToggles()
{
    constexpr std::size_t n = 24576;
    constexpr std::size_t at = 16384;
    const auto x = anoesis::test::sine(220.0, rate, n, 0.5);
    const auto none = [](eq::Equalizer&) {};
    const Knobs k{.bass = 12.0f, .treble = 12.0f, .trebleHz = 5000.0f};
    Knobs two = k;
    two.twoPole = true;

    std::cout << "\n### 6a. The mode change at a sample: the click (as table 5; Bass +12 dB at 110 Hz, Treble "
                 "+12 dB at 5 kHz, the peak law)\n\n"
                 "| Mode change | 1-pole -> 2-pole | 2-pole -> 1-pole |\n|---|---:|---:|\n";
    for (const auto& [name, change] : {
             std::pair{"hard (the new filters empty)", eq::ModeChange::hard},
             std::pair{"10 ms crossfade", eq::ModeChange::crossfade},
         })
    {
        const eq::Settings s{.modeChange = change};
        auto steadyOne = make(s, k);
        const auto one = renderAround(steadyOne, x, at, none, none);
        auto steadyTwo = make(s, two);
        const auto twoOut = renderAround(steadyTwo, x, at, none, none);
        auto up = make(s, k);
        const auto yUp = renderAround(up, x, at, none, [](eq::Equalizer& e) { e.setTwoPole(true); });
        auto down = make(s, two);
        const auto yDown = renderAround(down, x, at, none, [](eq::Equalizer& e) { e.setTwoPole(false); });
        std::cout << "| " << name << " | " << dbText(transitionClickDb(yUp, one, twoOut, at)) << " | "
                  << dbText(transitionClickDb(yDown, twoOut, one, at)) << " |\n";
    }

    Buffer dry{2, n};
    std::ranges::copy(x, dry.channel(0).begin());
    std::ranges::copy(x, dry.channel(1).begin());
    std::cout << "\n### 6b. The switch at a sample: the click (as table 6a)\n\n"
                 "| Mode | Switching | on -> off | off -> on |\n|---|---|---:|---:|\n";
    for (const bool twoPole : {false, true})
    {
        for (const auto& [name, sw] :
             {std::pair{"skip", eq::Switching::skip}, std::pair{"10 ms crossfade", eq::Switching::crossfade}})
        {
            Knobs kk = k;
            kk.twoPole = twoPole;
            const eq::Settings s{.switching = sw};
            auto steadyOn = make(s, kk);
            const auto onOut = renderAround(steadyOn, x, at, none, none);
            auto off = make(s, kk);
            const auto yOff = renderAround(off, x, at, none, [](eq::Equalizer& e) { e.setEnabled(false); });
            auto on = make(s, kk);
            const auto yOn = renderAround(
                on, x, at, [](eq::Equalizer& e) { e.setEnabledImmediately(false); },
                [](eq::Equalizer& e) { e.setEnabled(true); });
            std::cout << "| " << (twoPole ? "2-pole" : "1-pole") << " | " << name << " | "
                      << dbText(transitionClickDb(yOff, onOut, dry, at)) << " | "
                      << dbText(transitionClickDb(yOn, dry, onOut, at)) << " |\n";
        }
    }
}

// --- 7: silence ------------------------------------------------------------------------------------

void reportSilence()
{
    std::cout << "\n### 7. Silence after a 60 Hz tone at -1 dBFS: the time to -120 dB re the tone and to exact "
                 "zero, ms, and the subnormal outputs on the way (no flush-to-zero; Bass and Treble +15 dB, "
                 "BassFreq 13.75 Hz, TrebleFreq 440 Hz, the peak law; 20 s rendered)\n\n"
                 "| Mode | Map | States flushed | -120 dB | exact zero | subnormal outputs |\n"
                 "|---|---|---|---:|---:|---:|\n";
    constexpr std::size_t toneLength = 4800;
    constexpr std::size_t total = std::size_t{20} * 48000;
    for (const bool two : {false, true})
    {
        for (const auto map : {eq::Map::matched, eq::Map::bilinear})
        {
            if (two && map == eq::Map::matched)
            {
                continue;
            }
            for (const bool flush : {true, false})
            {
                auto e = make({.map = map, .flushStates = flush},
                              {.bass = 15.0f, .bassHz = 13.75f, .treble = 15.0f, .trebleHz = 440.0f, .twoPole = two});
                Buffer b{2, total};
                const auto tone = anoesis::test::sine(60.0, rate, toneLength, 0.89);
                std::ranges::copy(tone, b.channel(0).begin());
                std::ranges::copy(tone, b.channel(1).begin());
                anoesis::dsp::processInChunks(e, b.block(), hostBlock);
                std::size_t quiet = total;
                std::size_t zero = total;
                std::size_t subnormals = 0;
                const double threshold = 0.89 * std::pow(10.0, -6.0);
                for (std::size_t i = total; i-- > toneLength;)
                {
                    const float v = b.channel(0)[i];
                    if (std::fabs(v) > threshold && quiet == total)
                    {
                        quiet = i + 1;
                    }
                    if (std::fpclassify(v) != FP_ZERO && zero == total)
                    {
                        zero = i + 1;
                    }
                }
                for (std::size_t c = 0; c < 2; ++c)
                {
                    for (const auto v : b.channel(c))
                    {
                        subnormals += std::fpclassify(v) == FP_SUBNORMAL ? 1U : 0U;
                    }
                }
                const auto ms = [&](std::size_t i)
                {
                    // Still not silent in the last second: never, within the render.
                    return i + 48000 > total ? std::string{"never (20 s)"}
                                             : fixed(1000.0 * static_cast<double>(i - toneLength) / rate, 0);
                };
                std::cout << "| " << (two ? "2-pole" : "1-pole") << " | " << mapName(map) << " | "
                          << (flush ? "yes" : "no") << " | " << ms(quiet) << " | " << ms(zero) << " | " << subnormals
                          << " |\n";
            }
        }
    }
}

} // namespace

TEST_CASE("EQ report", "[.][eq-report]")
{
    reportShapes();
    reportNyquist();
    reportNormalizations();
    reportGrids();
    reportSteps();
    reportToggles();
    reportSilence();
    SUCCEED();
}
