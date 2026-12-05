// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The measurements behind docs/dsp/engine-oversampling.md (M1.8 task 5, stage
// 1), as its Markdown tables. Hidden:
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[engine-oversampling-report]"

#include "oversampling_support.hpp"

#include <anoesis/dsp/core/process_spec.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/generators/white_noise.hpp>
#include <anoesis/dsp/math/pitch.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/fft.hpp>
#include <anoesis/test/measure.hpp>
#include <anoesis/test/spectrum.hpp>
#include <anoesis/test/window.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::os;
using fx::FxIn;
using fx::FxParam;

namespace
{

constexpr std::array<std::size_t, 5> ratios{1, 2, 4, 8, 16};

std::string fixed(double x, int places = 1)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << x;
    return s.str();
}

void heading(std::string_view title, std::string_view columns, std::size_t count)
{
    std::cout << "\n" << title << "\n\n| " << columns << " |\n|";
    for (std::size_t i = 0; i < count; ++i)
    {
        std::cout << "---|";
    }
    std::cout << "\n";
}

void row(std::string_view name, const std::vector<std::string>& cells)
{
    std::cout << "| " << name << " |";
    for (const auto& c : cells)
    {
        std::cout << " " << c << " |";
    }
    std::cout << "\n";
}

/// One sine or saw slot, one voice, no drift.
Setup plain(dsp::Waveform wave, std::size_t length = 96000)
{
    Setup s;
    s.polyphony = 1;
    s.length = length;
    s.patch.waves[0] = wave;
    s.patch.cutoff = 10.0f;
    return s;
}

void steady(OversampledSynth& u)
{
    u.engine().voices().forEachVoice([](lib::Synth::Voice& v) { v.drift().setDepthCents(0.0f); });
}

// --- 1. The decimator ----------------------------------------------------------------------------

double phaseDelay(std::size_t ratio, double hz, double rate)
{
    constexpr std::size_t settle = 4096;
    constexpr std::size_t length = 65536;
    std::vector<float> in((settle + length) * ratio);
    const double w = 2.0 * std::numbers::pi * hz / (rate * static_cast<double>(ratio));
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        in[i] = static_cast<float>(std::cos(w * static_cast<double>(i)));
    }
    std::vector<float> out(settle + length);
    DecimatorChannel d;
    d.process(in, out, ratio);
    std::complex<double> sum;
    const double wOut = 2.0 * std::numbers::pi * hz / rate;
    for (std::size_t i = 0; i < length; ++i)
    {
        const double window = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / length));
        sum += window * static_cast<double>(out[settle + i]) * std::polar(1.0, -wOut * static_cast<double>(settle + i));
    }
    return -std::arg(sum); // radians
}

double groupDelay(std::size_t ratio, double hz, double rate)
{
    const double step = 5.0;
    const double d =
        std::remainder(phaseDelay(ratio, hz + step, rate) - phaseDelay(ratio, hz - step, rate), 2.0 * std::numbers::pi);
    return d * rate / (2.0 * std::numbers::pi * 2.0 * step);
}

// --- 2. Aliasing -----------------------------------------------------------------------------------

constexpr int highKey = 99; // 2489 Hz

template <typename F>
std::string aliases(const Settings& settings, const Setup& s, const std::vector<FxIn>& script, int key,
                    const F& configure)
{
    const auto r = renderOversampled(settings, s, script, configure);
    constexpr std::size_t n = 65536;
    const auto y = std::span{r.out.channel(0)}.subspan(s.length - n);
    const auto f0 = static_cast<double>(dsp::noteToFrequency(static_cast<float>(key)));
    const auto a = measureAliasing(y, f0, static_cast<double>(s.sampleRate), kaiserWindow(n, 20.0), 20000.0);
    return fixed(a.aliasToSignalDb, 0);
}

void aliasingOfTheVoice()
{
    heading("2. One voice, 44.1 kHz: everything that isn't a harmonic, up to 20 kHz, dB re the harmonics",
            "Source | Drive | 1x | 2x | 4x | 8x | 16x", 7);
    struct Case
    {
        std::string_view name;
        dsp::Waveform wave;
        float drive;
        float resonance;
        bool warm;
        bool bypassed = false;
    };
    const std::array cases{
        Case{
            .name = "saw, filter bypassed",
            .wave = dsp::Waveform::saw,
            .drive = 1.0f,
            .resonance = 0.0f,
            .warm = true,
            .bypassed = true,
        },
        Case{.name = "sine", .wave = dsp::Waveform::sine, .drive = 1.0f, .resonance = 0.0f, .warm = true},
        Case{.name = "sine", .wave = dsp::Waveform::sine, .drive = 4.0f, .resonance = 0.0f, .warm = true},
        Case{.name = "sine", .wave = dsp::Waveform::sine, .drive = 16.0f, .resonance = 0.0f, .warm = true},
        Case{.name = "saw", .wave = dsp::Waveform::saw, .drive = 1.0f, .resonance = 0.0f, .warm = true},
        Case{.name = "saw", .wave = dsp::Waveform::saw, .drive = 4.0f, .resonance = 0.0f, .warm = true},
        Case{.name = "saw, Resonance 7", .wave = dsp::Waveform::saw, .drive = 4.0f, .resonance = 7.0f, .warm = true},
        Case{.name = "saw, Warm off", .wave = dsp::Waveform::saw, .drive = 4.0f, .resonance = 0.0f, .warm = false},
    };
    for (const auto& c : cases)
    {
        std::vector<std::string> cells{fixed(static_cast<double>(c.drive), 0)};
        auto s = plain(c.wave);
        s.sampleRate = 44100.0f;
        s.patch.cutoff = 6.7f;
        s.patch.resonance = c.resonance;
        for (const auto ratio : ratios)
        {
            cells.push_back(aliases({.ratio = ratio}, s, {fx::press(0, highKey)}, highKey,
                                    [&](OversampledSynth& u)
                                    {
                                        steady(u);
                                        u.engine().voices().forEachVoice(
                                            [&](lib::Synth::Voice& v)
                                            {
                                                v.setWarm(c.warm);
                                                v.setFilterBypassed(0, c.bypassed);
                                                v.setFilterDrive(0, c.drive);
                                            });
                                    }));
        }
        row(c.name, cells);
    }
}

void aliasingOfTheDistortion()
{
    heading("3. The distortion on a sine at 2489 Hz, 44.1 kHz, Amount 7: the same measure",
            "Type | effects at N x | 1x | 2x | 4x | 8x | 16x", 7);
    constexpr std::array types{
        std::pair{"Overdrive", 0.0f},
        std::pair{"Foldback", 1.0f},
        std::pair{"Clip", 2.0f},
    };
    for (const auto& [name, type] : types)
    {
        for (const std::size_t inside : {std::size_t{7}, std::size_t{0}})
        {
            std::vector<std::string> cells{inside == 7 ? "yes" : "no"};
            auto s = plain(dsp::Waveform::sine);
            s.sampleRate = 44100.0f;
            for (const auto ratio : ratios)
            {
                const std::vector<FxIn> script{
                    fx::set(0, FxParam::distortionType, type),
                    fx::set(0, FxParam::distortionAmount, 7.0f),
                    fx::set(0, FxParam::distortionMix, 1.0f),
                    fx::set(0, FxParam::distortionOn, 1.0f),
                    fx::press(0, highKey),
                };
                cells.push_back(aliases({.ratio = ratio, .inside = inside}, s, script, highKey, steady));
            }
            row(name, cells);
        }
    }
}

// --- 4. What else a factor changes -----------------------------------------------------------------

std::vector<Complex> spectrumOf(const Buffer& b)
{
    constexpr std::size_t n = 131072;
    std::vector<double> x(n);
    for (std::size_t i = 0; i < std::min(n, b.numSamples()); ++i)
    {
        x[i] = static_cast<double>(b.channel(0)[i]);
    }
    return realFft(x);
}

/// The smallest difference over a delay of either, 20 Hz to 10 kHz, dB re `b`.
double alignedDifference(const std::vector<Complex>& a, const std::vector<Complex>& b, double rate)
{
    constexpr std::size_t n = 131072;
    const auto bin = [&](double hz)
    {
        return static_cast<std::size_t>(hz * static_cast<double>(n) / rate);
    };
    double reference = 0.0;
    for (auto k = bin(20.0); k < bin(10000.0); ++k)
    {
        reference += std::norm(b[k]);
    }
    double best = 1e300;
    for (int step = -240; step <= 240; ++step)
    {
        const double tau = 0.05 * step;
        const auto turn = std::polar(1.0, 2.0 * std::numbers::pi * tau / static_cast<double>(n));
        auto w = std::pow(turn, static_cast<double>(bin(20.0)));
        double sum = 0.0;
        for (auto k = bin(20.0); k < bin(10000.0); ++k)
        {
            sum += std::norm((a[k] * w) - b[k]);
            w *= turn;
        }
        best = std::min(best, sum);
    }
    return 10.0 * std::log10((best / reference) + 1e-20);
}

std::vector<FxIn> onlyEffect(std::size_t effect)
{
    std::vector<FxIn> e;
    for (const auto& p : fx::everyEffect())
    {
        if (fx::effectOf(p.param) == effect)
        {
            e.push_back(p);
        }
    }
    e.push_back(fx::press(0, 45));
    e.push_back(fx::press(6000, 52));
    e.push_back(fx::lift(30000, 45));
    e.push_back(fx::lift(40000, 52));
    return e;
}

void whatChanges()
{
    heading("4. The same notes at N x against 16x, 48 kHz, 20 Hz to 10 kHz, aligned: the difference, dB re the signal",
            "Patch | 1x | 2x | 4x | 8x", 5);
    struct Case
    {
        std::string_view name;
        Setup s;
        std::vector<FxIn> script;
        std::size_t inside = 7;
    };
    std::vector<Case> cases;
    cases.reserve(20);
    auto saw = plain(dsp::Waveform::saw, 120000);
    saw.patch.cutoff = 5.0f;
    saw.patch.release = {0.05f, 0.05f};
    saw.polyphony = 4;
    const auto notes = onlyEffect(99);
    cases.push_back({.name = "saw, LP12 half open", .s = saw, .script = notes});
    auto resonant = saw;
    resonant.patch.resonance = 5.0f;
    cases.push_back({.name = "+ Resonance 5", .s = resonant, .script = notes});
    auto plucked = saw;
    plucked.patch.cutoff = 1.0f;
    auto envelope = notes;
    envelope.insert(envelope.begin(), fx::route(0, 0, fx::Source::modEnv1, fx::Dest::cutoffAB, 6.0f));
    envelope.insert(envelope.begin(), fx::in(state::knob(0, fx::StateKnob::decay, 0.1f, 0)));
    envelope.insert(envelope.begin(), fx::in(state::knob(0, fx::StateKnob::sustain, 0.0f, 0)));
    cases.push_back({.name = "+ a mod envelope on the cutoff", .s = plucked, .script = envelope});
    auto lfo = notes;
    lfo.insert(lfo.begin(), fx::route(0, 0, fx::Source::lfo1, fx::Dest::cutoffAB, 3.0f));
    cases.push_back({.name = "+ LFO 1 on the cutoff", .s = saw, .script = lfo});
    constexpr std::array names{"distortion", "phaser", "chorus", "EQ", "reverb", "delay", "compressor"};
    for (std::size_t e = 0; e < names.size(); ++e)
    {
        cases.push_back({.name = names.at(e), .s = saw, .script = onlyEffect(e)});
    }
    for (const auto& c : cases)
    {
        const auto reference =
            spectrumOf(renderOversampled({.ratio = 16, .inside = c.inside}, c.s, c.script, steady).out);
        std::vector<std::string> cells;
        for (const std::size_t ratio : {std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{8}})
        {
            const auto y =
                spectrumOf(renderOversampled({.ratio = ratio, .inside = c.inside}, c.s, c.script, steady).out);
            cells.push_back(fixed(alignedDifference(y, reference, 48000.0), 0));
        }
        row(c.name, cells);
    }
}

// --- 5. Noise --------------------------------------------------------------------------------------

double bandPower(std::span<const float> y, double rate, double from, double to)
{
    const auto s = averagedPowerSpectrum(y, rate, hannWindow(4096));
    double p = 0.0;
    for (auto k = s.nearestBin(from); k < s.nearestBin(to); ++k)
    {
        p += s.power[k];
    }
    return 10.0 * std::log10(p);
}

// About 0 dB since stage 2: the slots use HeldNoise. Stage 1's table has the loss it cures.
void noiseLevel()
{
    heading("5. The Noise waveform, one voice, 48 kHz: its level against 1x, dB", "Filter, band | 2x | 4x | 8x | 16x",
            5);
    for (const bool driven : {false, true})
    {
        for (const auto& [from, to] : {std::pair{100.0, 2000.0}, std::pair{2000.0, 15000.0}})
        {
            auto s = plain(dsp::Waveform::noise, 240000);
            s.patch.cutoff = driven ? 4.0f : 10.0f;
            const auto level = [&](std::size_t ratio)
            {
                const auto r =
                    renderOversampled({.ratio = ratio}, s, {fx::press(0, 57)},
                                      [&](OversampledSynth& u)
                                      {
                                          u.engine().voices().forEachVoice(
                                              [&](lib::Synth::Voice& v) { v.setFilterDrive(0, driven ? 8.0f : 1.0f); });
                                      });
                return bandPower(std::span{r.out.channel(0)}.subspan(4096), 48000.0, from, to);
            };
            const double reference = level(1);
            std::vector<std::string> cells;
            for (const std::size_t ratio : {std::size_t{2}, std::size_t{4}, std::size_t{8}, std::size_t{16}})
            {
                cells.push_back(fixed(level(ratio) - reference));
            }
            row(std::string{driven ? "Drive 8, cutoff 4" : "open"} + ", " + fixed(from, 0) + "-" + fixed(to, 0) + " Hz",
                cells);
        }
    }
}

/// Ways to make noise at N x, through the same driven filter, decimated.
enum class NoiseSource : std::uint8_t
{
    drawn,  ///< white at N x
    scaled, ///< the same times sqrt(N)
    held,   ///< drawn at the host's rate, each sample N times
    smooth, ///< drawn at the host's rate, upsampled by the halfbands
};

template <std::size_t N>
void doubled(const std::array<float, N>& coefficients, std::vector<float>& x)
{
    dsp::HalfbandUpsampler<N> up{coefficients};
    std::vector<float> y(x.size() * 2);
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        up.process(x[i], y[2 * i], y[(2 * i) + 1]);
    }
    x = std::move(y);
}

std::vector<float> noiseAt(NoiseSource source, std::size_t n, std::size_t ratio)
{
    dsp::WhiteNoise noise{7};
    std::vector<float> x(source == NoiseSource::smooth ? n : n * ratio);
    float last = 0.0f;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        if (source != NoiseSource::held || i % ratio == 0)
        {
            last = noise.next();
        }
        x[i] = source == NoiseSource::scaled ? last * std::sqrt(static_cast<float>(ratio)) : last;
    }
    if (source == NoiseSource::smooth && ratio >= 4)
    {
        doubled(dsp::halfband::stage1, x);
        doubled(dsp::halfband::stage2, x);
    }
    if (source == NoiseSource::smooth && ratio == 16)
    {
        doubled(stage3, x);
        doubled(stage4, x);
    }
    return x;
}

void noiseSources()
{
    heading("6. Ways to keep the noise's level: white noise through LP24 at 2 kHz, drive 1 or 8, at 4x and 16x, dB "
            "re 1x, and its level at 10-20 kHz with no filter",
            "Source | drive 1, 4x | drive 1, 16x | drive 8, 4x | drive 8, 16x | no filter, 10-20 kHz, 16x", 6);
    const auto render = [](NoiseSource source, std::size_t ratio, float drive, float cutoff)
    {
        constexpr std::size_t n = 262144;
        auto in = noiseAt(source, n, ratio);
        dsp::LadderFilter f;
        constexpr std::size_t piece = 512;
        f.prepare({.sampleRate = 48000.0f * static_cast<float>(ratio), .maxBlockSize = piece, .numChannels = 1});
        f.setCutoff(std::max(cutoff, 20.0f));
        f.setResonance(0.0f);
        f.setDrive(drive);
        f.reset();
        for (std::size_t i = 0; i < in.size() && cutoff > 0.0f; i += piece)
        {
            std::array<float*, 1> channel{&in[i]};
            f.process({channel.data(), 1, piece});
        }
        std::vector<float> out(n);
        DecimatorChannel d;
        d.process(in, out, ratio);
        return out;
    };
    const auto level = [&](NoiseSource source, std::size_t ratio, float drive)
    {
        const auto y = render(source, ratio, drive, 2000.0f);
        return bandPower(std::span{y}.subspan(4096), 48000.0, 100.0, 10000.0);
    };
    for (const auto& [name, source] : {
             std::pair{"white at N x", NoiseSource::drawn},
             std::pair{"white at N x, times the square root of N", NoiseSource::scaled},
             std::pair{"white at the host's rate, each sample held", NoiseSource::held},
             std::pair{"white at the host's rate, upsampled", NoiseSource::smooth},
         })
    {
        std::vector<std::string> cells;
        for (const float drive : {1.0f, 8.0f})
        {
            const double reference = level(NoiseSource::drawn, 1, drive);
            for (const std::size_t ratio : {std::size_t{4}, std::size_t{16}})
            {
                cells.push_back(fixed(level(source, ratio, drive) - reference));
            }
        }
        const auto top = [&](NoiseSource from, std::size_t ratio)
        {
            const auto y = render(from, ratio, 1.0f, 0.0f);
            return bandPower(std::span{y}.subspan(4096), 48000.0, 10000.0, 20000.0);
        };
        cells.push_back(fixed(top(source, 16) - top(NoiseSource::drawn, 1)));
        row(name, cells);
    }
}

} // namespace

TEST_CASE("The oversampling options: the report (M1.8 task 5)", "[.][engine-oversampling-report]")
{
    heading("1. The decimator, 44.1 kHz: group delay in host samples", "Factor | 30 Hz | 10 kHz | 15 kHz | 19 kHz", 5);
    for (const std::size_t ratio : {std::size_t{2}, std::size_t{4}, std::size_t{8}, std::size_t{16}})
    {
        std::vector<std::string> cells;
        for (const double hz : {30.0, 10000.0, 15000.0, 19000.0})
        {
            cells.push_back(fixed(groupDelay(ratio, hz, 44100.0), 2));
        }
        row(std::to_string(ratio) + "x", cells);
    }
    aliasingOfTheVoice();
    aliasingOfTheDistortion();
    whatChanges();
    noiseLevel();
    noiseSources();
    SUCCEED();
}
