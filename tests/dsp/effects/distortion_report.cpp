// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The distortion report (M1.7 task 1, stage 1; docs/dsp/distortion.md):
// measures the candidates in distortion_candidates.hpp and prints the
// doc's tables.
//
//  1. The shapes: THD and the 2nd harmonic against Amount, each shaper.
//  2. Amount's law: where THD passes 1%, 10% and 30%, in dB and linear.
//  3. Level against Amount: each make-up, on a saw at full scale and a sine
//     at -12 dBFS.
//  4. Aliasing against oversampling, each shaper and Bitcrush.
//  5. Dry/Wet: the response at 50%, each placement; equal power's bump.
//  6. Decimate: the hold rate at three host rates; images against jitter.
//  7. Bitcrush: DC, each quantiser; in-band noise inside and at the host rate.
//  8. A knob step: the click, stepped or ramped.
//  9. The switch: the click at a toggle, skip against crossfade.
// 10. Silence: the time to exact zero after the input stops.
//
// Hidden from the default run; run it in an optimised build (about 30 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[distortion-report]"
//
// CPU: the "[distortion]" benchmarks (tools/bench.sh "[distortion]").

#include "../filters/filter_control_support.hpp"
#include "distortion_candidates.hpp"

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/measure.hpp>
#include <anoesis/test/signals.hpp>
#include <anoesis/test/spectrum.hpp>
#include <anoesis/test/window.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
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

namespace dist = anoesis::test::distortion;
using anoesis::dsp::OversamplingFactor;
using anoesis::test::Buffer;

namespace
{

constexpr float rate = 48000.0f;
constexpr std::size_t fftSize = 65536;
constexpr std::size_t warmUp = 8192;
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

double toDb(double ratio)
{
    return ratio > 0.0 ? 20.0 * std::log10(ratio) : -std::numeric_limits<double>::infinity();
}

/// A band-limited saw (harmonics below 20 kHz), scaled to a peak of `peak`.
std::vector<float> saw(double hz, double sampleRate, std::size_t n, double peak)
{
    std::vector<double> x(n, 0.0);
    for (std::size_t k = 1; static_cast<double>(k) * hz < 20000.0; ++k)
    {
        const double w = 2.0 * std::numbers::pi * static_cast<double>(k) * hz / sampleRate;
        const double a = (k % 2 == 1 ? 1.0 : -1.0) / static_cast<double>(k);
        for (std::size_t i = 0; i < n; ++i)
        {
            x[i] += a * std::sin(w * static_cast<double>(i));
        }
    }
    double top = 0.0;
    for (const auto v : x)
    {
        top = std::max(top, std::fabs(v));
    }
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        out[i] = static_cast<float>(x[i] * peak / top);
    }
    return out;
}

dist::Distortion make(dist::Type type, const dist::Settings& settings, float amount, float wet, float sampleRate = rate)
{
    dist::Distortion d{settings};
    d.setType(type);
    d.prepare({.sampleRate = sampleRate, .maxBlockSize = hostBlock, .numChannels = 2});
    d.setAmountImmediately(amount);
    d.setDryWetImmediately(wet);
    return d;
}

/// Renders a mono signal (on both channels) in host blocks; returns the left.
std::vector<float> renderMono(dist::Distortion& d, std::span<const float> x)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    auto const all = b.block();
    for (std::size_t at = 0; at < x.size(); at += hostBlock)
    {
        d.process(all.subBlock(at, std::min(hostBlock, x.size() - at)));
    }
    return {b.channel(0).begin(), b.channel(0).end()};
}

/// The steady part of a render: fftSize samples after the warm-up.
std::vector<float> steady(const std::vector<float>& y)
{
    return {y.begin() + static_cast<std::ptrdiff_t>(warmUp), y.begin() + static_cast<std::ptrdiff_t>(warmUp + fftSize)};
}

std::vector<float> steadyRender(dist::Type type, const dist::Settings& s, float amount, float wet,
                                const std::vector<float>& input, float sampleRate = rate)
{
    auto d = make(type, s, amount, wet, sampleRate);
    return steady(renderMono(d, input));
}

double rms(std::span<const float> x)
{
    double sum = 0.0;
    for (const auto v : x)
    {
        sum += static_cast<double>(v) * v;
    }
    return std::sqrt(sum / static_cast<double>(x.size()));
}

double mean(std::span<const float> x)
{
    double sum = 0.0;
    for (const auto v : x)
    {
        sum += v;
    }
    return sum / static_cast<double>(x.size());
}

struct Shaper
{
    const char* name;
    dist::Type type;
    dist::Settings settings;
};

Shaper shaper(const char* name, dist::Type type, const dist::Settings& settings)
{
    return {.name = name, .type = type, .settings = settings};
}

std::vector<Shaper> shapers(dist::DriveLaw law = dist::DriveLaw::decibels)
{
    using enum dist::OverdriveShape;
    using enum dist::FoldShape;
    std::vector<Shaper> all;
    all.push_back(shaper("Overdrive tanh", dist::Type::overdrive, {.overdrive = tanh, .driveLaw = law}));
    all.push_back(shaper("Overdrive cubic", dist::Type::overdrive, {.overdrive = cubic, .driveLaw = law}));
    all.push_back(shaper("Overdrive asymmetric", dist::Type::overdrive, {.overdrive = asymmetric, .driveLaw = law}));
    all.push_back(shaper("Foldback triangle", dist::Type::foldback, {.fold = triangle, .driveLaw = law}));
    all.push_back(shaper("Foldback sine", dist::Type::foldback, {.fold = sine, .driveLaw = law}));
    all.push_back(shaper("Clip", dist::Type::clip, {.driveLaw = law}));
    return all;
}

const char* makeUpName(dist::MakeUp m)
{
    switch (m)
    {
    case dist::MakeUp::none:
        return "none";
    case dist::MakeUp::inverse:
        return "1/g";
    case dist::MakeUp::squareRoot:
        return "1/sqrt g";
    }
    return "";
}

constexpr std::array amounts{0.0f, 0.3f, 1.0f, 2.0f, 3.0f, 5.0f, 7.5f, 10.0f};

// --- 1, 2: the shapes and Amount's law ---------------------------------------------------------

void reportShapes()
{
    const double f0 = anoesis::test::coherentFrequency(220.0, rate, fftSize);
    const auto input = anoesis::test::sine(f0, rate, warmUp + fftSize, 0.5);
    const auto window = anoesis::test::blackmanHarrisWindow(fftSize);

    std::cout << "\n### 1. THD against Amount (220 Hz sine at -6 dBFS, 4x, wet, dB law)\n\n| Shape |";
    for (const auto a : amounts)
    {
        std::cout << " " << fixed(a, 1) << " |";
    }
    std::cout << " H2 at 3 | DC at 3 |\n|---|";
    for (std::size_t i = 0; i < amounts.size() + 2; ++i)
    {
        std::cout << "---:|";
    }
    std::cout << "\n";
    for (const auto& sh : shapers())
    {
        std::cout << "| " << sh.name << " |";
        for (const auto a : amounts)
        {
            const auto y = steadyRender(sh.type, sh.settings, a, 1.0f, input);
            std::cout << " " << fixed(100.0 * anoesis::test::measureThd(y, f0, rate, window, 80), 2) << "% |";
        }
        const auto y = steadyRender(sh.type, sh.settings, 3.0f, 1.0f, input);
        const auto h = anoesis::test::measureHarmonics(y, f0, rate, window, 20000.0);
        std::cout << " " << dbText(toDb(h[1] / h[0])) << " | " << fixed(mean(y), 5) << " |\n";
    }

    std::cout << "\n### 2. Where THD passes 1%, 10%, 30% (Amount; same signal)\n\n"
                 "| Shape | Law | 1% | 10% | 30% | THD at 0.3 |\n|---|---|---:|---:|---:|---:|\n";
    for (const auto law : {dist::DriveLaw::decibels, dist::DriveLaw::linear})
    {
        for (const auto& sh : shapers(law))
        {
            std::array<double, 3> passAt{-1.0, -1.0, -1.0};
            constexpr std::array marks{0.01, 0.10, 0.30};
            for (int step = 0; step <= 200; ++step)
            {
                const float a = 0.05f * static_cast<float>(step);
                const auto y = steadyRender(sh.type, sh.settings, a, 1.0f, input);
                const double thd = anoesis::test::measureThd(y, f0, rate, window, 80);
                for (std::size_t m = 0; m < marks.size(); ++m)
                {
                    if (passAt[m] < 0.0 && thd >= marks[m])
                    {
                        passAt[m] = a;
                    }
                }
            }
            const auto y = steadyRender(sh.type, sh.settings, 0.3f, 1.0f, input);
            std::cout << "| " << sh.name << " | " << (law == dist::DriveLaw::decibels ? "dB" : "linear") << " |";
            for (const auto p : passAt)
            {
                std::cout << " " << (p < 0.0 ? std::string{"never"} : fixed(p, 2)) << " |";
            }
            std::cout << " " << fixed(100.0 * anoesis::test::measureThd(y, f0, rate, window, 80), 2) << "% |\n";
        }
    }
}

// --- 3: level against Amount -------------------------------------------------------------------

void reportLevels()
{
    const auto sawInput = saw(110.0, rate, warmUp + fftSize, 1.0);
    const auto sineInput = anoesis::test::sine(1000.0, rate, warmUp + fftSize, 0.25);
    const double sawRms = rms(std::span{sawInput}.subspan(warmUp, fftSize));
    const double sineRms = rms(std::span{sineInput}.subspan(warmUp, fftSize));

    std::cout << "\n### 3. Output RMS re input against Amount, dB (wet, dB law)\n\n"
                 "| Shape | Make-up | Signal | 0 | 2.5 | 5 | 7.5 | 10 | Peak at 10 |\n"
                 "|---|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto& sh : shapers())
    {
        for (const auto mk : {dist::MakeUp::none, dist::MakeUp::squareRoot, dist::MakeUp::inverse})
        {
            auto s = sh.settings;
            s.makeUp = mk;
            for (const auto& [signal, input, ref] :
                 {std::tuple{"saw 0 dBFS", &sawInput, sawRms}, std::tuple{"sine -12", &sineInput, sineRms}})
            {
                std::cout << "| " << sh.name << " | " << makeUpName(mk) << " | " << signal << " |";
                float peak = 0.0f;
                for (const auto a : {0.0f, 2.5f, 5.0f, 7.5f, 10.0f})
                {
                    const auto y = steadyRender(sh.type, s, a, 1.0f, *input);
                    std::cout << " " << fixed(toDb(rms(y) / ref), 1) << " |";
                    if (a >= 10.0f)
                    {
                        for (const auto v : y)
                        {
                            peak = std::max(peak, std::fabs(v));
                        }
                    }
                }
                std::cout << " " << fixed(peak, 2) << " |\n";
            }
        }
    }
}

// --- 4: aliasing -------------------------------------------------------------------------------

void reportAliasing()
{
    const double f0 = anoesis::test::coherentFrequency(2500.0, rate, fftSize);
    const auto input = anoesis::test::sine(f0, rate, warmUp + fftSize, 0.5);
    const auto window = anoesis::test::blackmanHarrisWindow(fftSize);

    std::cout << "\n### 4. Aliasing: non-harmonic power below 20 kHz re the harmonics, dB "
                 "(2.5 kHz sine at -6 dBFS, wet)\n\n"
                 "| Type | Amount | 1x | 2x | 4x | 4x worst tone |\n|---|---:|---:|---:|---:|---:|\n";
    auto rows = shapers();
    rows.push_back({.name = "Bitcrush", .type = dist::Type::bitcrush, .settings = {}});
    for (const auto& sh : rows)
    {
        for (const auto a : {3.0f, 5.0f, 10.0f})
        {
            std::cout << "| " << sh.name << " | " << fixed(a, 0) << " |";
            anoesis::test::AliasingResult four{};
            for (const auto f : {OversamplingFactor::none, OversamplingFactor::two, OversamplingFactor::four})
            {
                auto s = sh.settings;
                s.factor = f;
                const auto y = steadyRender(sh.type, s, a, 1.0f, input);
                const auto r = anoesis::test::measureAliasing(y, f0, rate, window, 20000.0);
                std::cout << " " << dbText(r.aliasToSignalDb) << " |";
                four = r;
            }
            std::cout << " " << dbText(four.worstAliasDb) << " at " << fixed(four.worstAliasHz / 1000.0, 2)
                      << " kHz |\n";
        }
    }
}

// --- 5: Dry/Wet --------------------------------------------------------------------------------

void reportDryWet()
{
    std::cout << "\n### 5. Dry/Wet at 50%: the response of Clip at Amount 0 to a sine at 0.1 (linear there)\n\n"
                 "| Placement | Law | 1 kHz | 5 kHz | 10 kHz | 15 kHz | 20 kHz | Deepest dip below 20 kHz |\n"
                 "|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto& [name, place] : {
             std::pair{"inside (oversampled)", dist::MixPlace::oversampled},
             std::pair{"host, unaligned", dist::MixPlace::hostUnaligned},
             std::pair{"host, delayed 4", dist::MixPlace::hostDelayed},
         })
    {
        for (const auto law : {dist::MixLaw::linear, dist::MixLaw::equalPower})
        {
            const anoesis::test::MonoProcess process = [&](std::span<const float> x)
            {
                auto d = make(dist::Type::clip, {.mixPlace = place, .mixLaw = law}, 0.0f, 0.5f);
                return renderMono(d, x);
            };
            std::cout << "| " << name << " | " << (law == dist::MixLaw::linear ? "linear" : "equal power") << " |";
            for (const double hz : {1000.0, 5000.0, 10000.0, 15000.0, 20000.0})
            {
                std::cout << " " << fixed(anoesis::test::measureResponseAt(process, hz, rate, 0.1).magnitudeDb, 2)
                          << " |";
            }
            double worst = 0.0;
            double worstHz = 0.0;
            for (int k = 0; k <= 160; ++k)
            {
                const double hz = 20.0 * std::pow(1000.0, static_cast<double>(k) / 160.0);
                const double db = anoesis::test::measureResponseAt(process, hz, rate, 0.1, 2048, 8192).magnitudeDb;
                if (db < worst)
                {
                    worst = db;
                    worstHz = hz;
                }
            }
            std::cout << " " << fixed(worst, 1) << " dB at " << fixed(worstHz / 1000.0, 2) << " kHz |\n";
        }
    }
}

// --- 6: Decimate -------------------------------------------------------------------------------

/// Power at the S&H's images k R +- f (and f itself) against everything else
/// below 20 kHz: what the hold's jitter spreads.
double imagesToJitterDb(std::span<const float> y, double f, double holdRate, double sampleRate)
{
    const auto window = anoesis::test::blackmanHarrisWindow(fftSize);
    const auto spectrum = anoesis::test::powerSpectrum(y, sampleRate, window);
    const std::size_t lobe = window.mainLobeBins + 2;
    std::vector<bool> isImage(spectrum.power.size(), false);
    const auto mark = [&](double hz)
    {
        if (hz <= 0.0 || hz >= 0.5 * sampleRate)
        {
            return;
        }
        const auto centre = spectrum.nearestBin(hz);
        for (std::size_t k = centre > lobe ? centre - lobe : 0; k <= centre + lobe && k < isImage.size(); ++k)
        {
            isImage[k] = true;
        }
    };
    mark(f);
    for (int k = 1; (static_cast<double>(k) * holdRate) - f < 0.5 * sampleRate; ++k)
    {
        mark(std::fabs((static_cast<double>(k) * holdRate) - f));
        mark((static_cast<double>(k) * holdRate) + f);
    }
    double images = 0.0;
    double rest = 0.0;
    for (std::size_t k = 1; k < spectrum.power.size(); ++k)
    {
        if (spectrum.frequencyOf(k) >= 20000.0)
        {
            break;
        }
        (isImage[k] ? images : rest) += spectrum.power[k];
    }
    return 10.0 * std::log10(rest / images);
}

void reportDecimate()
{
    std::cout << "\n### 6a. Decimate's hold rate in Hz against the host rate\n\n"
                 "| Amount | seconds, any rate | whole samples at 44.1 kHz | at 48 kHz | at 96 kHz |\n"
                 "|---:|---:|---:|---:|---:|\n";
    for (const auto a : {1.0f, 2.0f, 3.0f, 5.0f, 7.5f, 10.0f})
    {
        std::cout << "| " << fixed(a, 1) << " | " << fixed(1.0 / dist::holdSeconds(a), 0) << " |";
        for (const double fs : {44100.0, 48000.0, 96000.0})
        {
            std::cout << " " << fixed(fs / static_cast<double>(dist::holdHostSamples(a)), 0) << " |";
        }
        std::cout << "\n";
    }

    const double f = anoesis::test::coherentFrequency(1000.0, rate, fftSize);
    const auto input = anoesis::test::sine(f, rate, warmUp + fftSize, 0.5);
    std::cout << "\n### 6b. Decimate: hold jitter, non-image power re the images below 20 kHz, dB (1 kHz sine)\n\n"
                 "| Amount | hold rate | seconds, 4x | seconds, 1x | whole samples, 4x | whole samples, 1x |\n"
                 "|---:|---:|---:|---:|---:|---:|\n";
    for (const auto a : {3.0f, 4.0f, 6.0f, 7.0f})
    {
        const double secondsRate = 1.0 / dist::holdSeconds(a);
        const double samplesRate = rate / static_cast<double>(dist::holdHostSamples(a));
        std::cout << "| " << fixed(a, 1) << " | " << fixed(secondsRate, 0) << " / " << fixed(samplesRate, 0) << " |";
        for (const auto& [clock, crush] : {
                 std::pair{dist::HoldClock::absoluteHz, dist::CrushRate::inside},
                 std::pair{dist::HoldClock::absoluteHz, dist::CrushRate::host},
                 std::pair{dist::HoldClock::hostSamples, dist::CrushRate::inside},
                 std::pair{dist::HoldClock::hostSamples, dist::CrushRate::host},
             })
        {
            const auto y = steadyRender(dist::Type::decimate, {.holdClock = clock, .crushRate = crush}, a, 1.0f, input);
            const double hr = clock == dist::HoldClock::absoluteHz ? secondsRate : samplesRate;
            std::cout << " " << fixed(imagesToJitterDb(y, f, hr, rate), 1) << " |";
        }
        std::cout << "\n";
    }
}

// --- 7: Bitcrush -------------------------------------------------------------------------------

void reportBitcrush()
{
    const auto input = anoesis::test::sine(441.0, rate, warmUp + fftSize, 0.5);
    std::cout
        << "\n### 7a. Bitcrush's DC (441 Hz sine at -6 dBFS; and silence), in steps\n\n"
           "| Quantiser | Amount 4 (10 bits) | 8 (4 bits) | 10 (1 bit) | silence at 8 |\n|---|---:|---:|---:|---:|\n";
    const std::vector<float> silence(warmUp + fftSize, 0.0f);
    for (const auto& [name, q] : {
             std::pair{"mid-tread (round)", dist::Quantiser::midTread},
             std::pair{"floor (truncate)", dist::Quantiser::floor},
             std::pair{"mid-rise", dist::Quantiser::midRise},
         })
    {
        std::cout << "| " << name << " |";
        for (const auto a : {4.0f, 8.0f, 10.0f})
        {
            const double step = std::pow(2.0, 1.0 - static_cast<double>(dist::crushBits(dist::BitsLaw::continuous, a)));
            const auto y = steadyRender(dist::Type::bitcrush, {.quantiser = q, .crushRate = dist::CrushRate::host}, a,
                                        1.0f, input);
            std::cout << " " << fixed(mean(y) / step, 3) << " |";
        }
        const double step = std::pow(2.0, 1.0 - static_cast<double>(dist::crushBits(dist::BitsLaw::continuous, 8.0f)));
        const auto y = steadyRender(dist::Type::bitcrush, {.quantiser = q, .crushRate = dist::CrushRate::host}, 8.0f,
                                    1.0f, silence);
        std::cout << " " << fixed(mean(y) / step, 3) << " |\n";
    }

    const double f0 = anoesis::test::coherentFrequency(1000.0, rate, fftSize);
    const auto tone = anoesis::test::sine(f0, rate, warmUp + fftSize, 0.5);
    const auto window = anoesis::test::blackmanHarrisWindow(fftSize);
    std::cout << "\n### 7b. Bitcrush: non-harmonic power below 20 kHz re the harmonics, dB "
                 "(1 kHz sine at -6 dBFS)\n\n"
                 "| Amount | bits | inside 4x | at the host rate |\n|---:|---:|---:|---:|\n";
    for (const auto a : {2.0f, 5.0f, 8.0f, 9.5f})
    {
        std::cout << "| " << fixed(a, 1) << " | " << fixed(dist::crushBits(dist::BitsLaw::continuous, a), 2) << " |";
        for (const auto crush : {dist::CrushRate::inside, dist::CrushRate::host})
        {
            const auto y = steadyRender(dist::Type::bitcrush, {.crushRate = crush}, a, 1.0f, tone);
            std::cout << " " << dbText(anoesis::test::measureAliasing(y, f0, rate, window, 20000.0).aliasToSignalDb)
                      << " |";
        }
        std::cout << "\n";
    }
}

// --- 8, 9: steps and the switch ---------------------------------------------------------------

/// A stereo render of `x` (on both channels): `before` applied, the first
/// `at` samples in host blocks, then `change` applied, the rest in host
/// blocks.
template <typename Before, typename Change>
Buffer renderAround(dist::Distortion& d, const std::vector<float>& x, std::size_t at, Before before, Change change)
{
    Buffer b{2, x.size()};
    std::ranges::copy(x, b.channel(0).begin());
    std::ranges::copy(x, b.channel(1).begin());
    auto const all = b.block();
    before(d);
    for (std::size_t from = 0; from < x.size(); from += hostBlock)
    {
        const auto end = std::min({from + hostBlock, x.size(), from < at ? at : x.size()});
        if (from == at)
        {
            change(d);
        }
        d.process(all.subBlock(from, end - from));
        if (end != from + hostBlock && end == at)
        {
            from = at - hostBlock; // continue from the change's sample
        }
    }
    return b;
}

/// The click of a transition at `at`: energy above 1 kHz (filters.md's
/// measure: a Hann 4096 centred 32 samples after `at`, both channels, re an
/// instant unit step's) of the render less an inaudible reference, a 50 ms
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

/// filters.md's click measure on the render itself: for a constant input
/// the output is constant on both sides, so only the transition has energy
/// above 1 kHz.
double clickDb(const Buffer& y, std::size_t at)
{
    const Buffer zero{2, y.numSamples()};
    return transitionClickDb(y, zero, zero, at);
}

void reportSteps()
{
    constexpr std::size_t n = 16384;
    constexpr std::size_t at = 8192;
    const std::vector<float> x(n, 0.3f);
    const auto none = [](dist::Distortion&) {};

    std::cout
        << "\n### 8. A knob step at a sample: the click (energy above 1 kHz re a unit step, dB; "
           "a constant input of 0.3)\n\n"
           "| Type | Step | output step | stepped | 32-sample ramp | 10 ms ramp |\n|---|---|---:|---:|---:|---:|\n";
    auto rows = shapers();
    rows.push_back({.name = "Bitcrush", .type = dist::Type::bitcrush, .settings = {}});
    for (const auto& sh : rows)
    {
        for (const bool wetStep : {false, true})
        {
            if (wetStep && sh.type != dist::Type::clip)
            {
                continue;
            }
            const float a0 = wetStep ? 6.0f : 2.0f;
            const float a1 = 6.0f;
            const float w0 = wetStep ? 0.0f : 1.0f;
            std::cout << "| " << sh.name << " | " << (wetStep ? "Dry/Wet 0 -> 100% at Amount 6" : "Amount 2 -> 6")
                      << " |";
            bool first = true;
            for (const float ramp : {0.0f, 32.0f / rate, 0.01f})
            {
                auto s = sh.settings;
                s.rampSeconds = ramp;
                auto d = make(sh.type, s, a0, w0);
                const auto y = renderAround(d, x, at, none,
                                            [&](dist::Distortion& dd)
                                            {
                                                dd.setAmount(a1);
                                                dd.setDryWet(1.0f);
                                            });
                if (first)
                {
                    std::cout << " " << fixed(y.channel(0)[at + 2048] - y.channel(0)[at - 1], 3) << " |";
                    first = false;
                }
                std::cout << " " << dbText(clickDb(y, at)) << " |";
            }
            std::cout << "\n";
        }
    }
}

void reportSwitch()
{
    constexpr std::size_t n = 16384;
    constexpr std::size_t at = 8192;
    const auto none = [](dist::Distortion&) {};
    const auto off = [](dist::Distortion& d)
    {
        d.setEnabled(false);
    };
    const auto startOff = [](dist::Distortion& d)
    {
        d.setEnabledImmediately(false);
    };
    const auto on = [](dist::Distortion& d)
    {
        d.setEnabled(true);
    };
    std::cout
        << "\n### 9. The switch at a sample: the click (energy above 1 kHz re a unit step, dB; Overdrive, wet)\n\n"
           "| Input | Amount | Switching | on -> off | off -> on |\n|---|---:|---|---:|---:|\n";
    const auto sine = anoesis::test::sine(110.0, rate, n, 0.5);
    const std::vector<float> dc(n, 0.3f);
    for (const auto& [input, x, levels] : {
             std::tuple{"110 Hz sine, -6 dBFS", &sine, std::vector{0.0f}},
             std::tuple{"constant 0.3", &dc, std::vector{0.0f, 2.0f, 6.0f}},
         })
    {
        for (const auto amount : levels)
        {
            for (const auto& [name, sw] :
                 {std::pair{"skip", dist::Switching::skip}, std::pair{"10 ms crossfade", dist::Switching::crossfade}})
            {
                // The sine's reference is a 50 ms crossfade of the steady
                // outputs (Amount 0: little above 1 kHz of its own); the
                // constant's output is constant on both sides.
                auto steadyOn = make(dist::Type::overdrive, {.switching = sw}, amount, 1.0f);
                const auto onOut = renderAround(steadyOn, *x, at, none, none);
                Buffer offOut{2, n};
                std::ranges::copy(*x, offOut.channel(0).begin());
                std::ranges::copy(*x, offOut.channel(1).begin());
                const bool isSine = x == &sine;
                const Buffer zero{2, n};

                auto down = make(dist::Type::overdrive, {.switching = sw}, amount, 1.0f);
                const auto yDown = renderAround(down, *x, at, none, off);
                auto up = make(dist::Type::overdrive, {.switching = sw}, amount, 1.0f);
                const auto yUp = renderAround(up, *x, at, startOff, on);
                std::cout << "| " << input << " | " << fixed(amount, 0) << " | " << name << " | "
                          << dbText(isSine ? transitionClickDb(yDown, onOut, offOut, at) : clickDb(yDown, at)) << " | "
                          << dbText(isSine ? transitionClickDb(yUp, offOut, onOut, at) : clickDb(yUp, at)) << " |\n";
            }
        }
    }
}

// --- 10: silence -------------------------------------------------------------------------------

void reportSilence()
{
    constexpr std::size_t tone = 4800;
    constexpr std::size_t n = tone + (std::size_t{3} * 48000);
    std::vector<float> x(n, 0.0f);
    const auto s = anoesis::test::sine(220.0, rate, tone, 0.9);
    std::ranges::copy(s, x.begin());
    std::cout << "\n### 10. Silence: time from the input's end to exact zero out, ms (no FTZ; Amount 5, wet)\n\n"
                 "| Type | 4x | 1x |\n|---|---:|---:|\n";
    auto rows = shapers();
    rows.push_back({.name = "Decimate", .type = dist::Type::decimate, .settings = {}});
    rows.push_back({.name = "Bitcrush", .type = dist::Type::bitcrush, .settings = {}});
    for (const auto& sh : rows)
    {
        std::cout << "| " << sh.name << " |";
        for (const auto f : {OversamplingFactor::four, OversamplingFactor::none})
        {
            auto settings = sh.settings;
            settings.factor = f;
            auto d = make(sh.type, settings, 5.0f, 1.0f);
            const auto y = renderMono(d, x);
            std::size_t last = 0;
            for (std::size_t i = 0; i < n; ++i)
            {
                if (y[i] > 0.0f || y[i] < 0.0f)
                {
                    last = i;
                }
            }
            if (last + 1 >= n)
            {
                std::cout << " > 3000 |";
            }
            else
            {
                std::cout << " " << fixed(1000.0 * static_cast<double>(last + 1 - tone) / rate, 1) << " |";
            }
        }
        std::cout << "\n";
    }
}

} // namespace

TEST_CASE("Distortion report: the stage-1 candidates", "[.][distortion-report]")
{
    std::cout << "## Distortion report (M1.7 task 1, stage 1)\n";
    reportShapes();
    reportLevels();
    reportAliasing();
    reportDryWet();
    reportDecimate();
    reportBitcrush();
    reportSteps();
    reportSwitch();
    reportSilence();
    SUCCEED();
}
