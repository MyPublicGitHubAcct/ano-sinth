// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The chain report (M1.7 task 8, stage 1; docs/dsp/effects-chain.md):
// measures the candidates in chain_candidates.hpp and prints the doc's
// tables.
//
//  1. Latency: each oversampled effect's and their sums, at DC and across
//     the band.
//  2. The domains: separate round trips against shared ones.
//  3. What is reported: each latency candidate's report against the
//     measured delay, and the comb a switch makes as it crossfades.
//  4. Levels through the chain: the peak and RMS after each stage.
//  5. At rest: each effect's and the chain's time to rest after a signal.
//  6. The flush across blocks: the largest difference between host blocks
//     of 37 and 4096 after a long silence, per effect.
//  7. Skipping at rest: what it does to the blocks' independence.
//
// Hidden from the default run; run it in an optimised build (about 20 s):
//
//   cmake --build --preset relwithdebinfo --target anoesis_dsp_tests
//   build/relwithdebinfo/tests/dsp/anoesis_dsp_tests "[chain-report]"
//
// CPU: the "[chain]" benchmarks (tools/bench.sh "[chain]").

#include "chain_candidates.hpp"
#include "chain_support.hpp"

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
#include <functional>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace ch = anoesis::test::chain;
using anoesis::dsp::ProcessSpec;
using anoesis::test::Buffer;

namespace
{

constexpr float rate = 48000.0f;
constexpr std::size_t hostBlock = 512;

ProcessSpec specAt(float r)
{
    return {.sampleRate = r, .maxBlockSize = 4096, .numChannels = 2};
}

std::string fixed(double v, int places)
{
    std::ostringstream s;
    s << std::fixed << std::setprecision(places) << v;
    return s.str();
}

std::string sci(double v)
{
    std::ostringstream s;
    s << std::scientific << std::setprecision(1) << v;
    return s.str();
}

Buffer stereo(std::span<const float> mono)
{
    Buffer b{2, mono.size()};
    std::ranges::copy(mono, b.channel(0).begin());
    std::ranges::copy(mono, b.channel(1).begin());
    return b;
}

using On = std::array<bool, ch::numOversampled>;

const std::vector<std::pair<std::string, On>>& combos()
{
    static const std::vector<std::pair<std::string, On>> c{
        {"none", {false, false, false}},  {"distortion", {true, false, false}},     {"phaser", {false, true, false}},
        {"chorus", {false, false, true}}, {"phaser + chorus", {false, true, true}}, {"all three", {true, true, true}},
    };
    return c;
}

/// The chain with the oversampled effects `on` at Dry/Wet 0 (each its round
/// trip, so the chain is linear), as a mono process.
anoesis::test::MonoProcess roundTrips(const ch::Settings& s, On on, float r)
{
    return [s, on, r](std::span<const float> in)
    {
        ch::Chain chain{s};
        chain.distortion().setDryWetImmediately(0.0f);
        chain.phaser().setDryWetImmediately(0.0f);
        chain.chorus().setDryWetImmediately(0.0f);
        for (std::size_t i = 0; i < ch::numOversampled; ++i)
        {
            chain.setEnabledImmediately(static_cast<ch::Effect>(i), on[i]);
        }
        chain.prepare(specAt(r));
        auto out = ch::render(chain, stereo(in), hostBlock);
        return std::vector<float>(out.channel(0).begin(), out.channel(0).end());
    };
}

/// Phase delay at `hz`, in samples.
double phaseDelay(const anoesis::test::MonoProcess& p, double hz, double r)
{
    const auto point = anoesis::test::measureResponseAt(p, hz, r);
    double phase = point.phaseRadians;
    if (phase > 0.0)
    {
        phase -= 2.0 * std::numbers::pi;
    }
    return -phase * r / (2.0 * std::numbers::pi * hz);
}

/// Group delay at `hz`, in samples: -d(phase)/d(omega) across +-1%.
double groupDelay(const anoesis::test::MonoProcess& p, double hz, double r)
{
    const double lo = hz * 0.99;
    const double hi = hz * 1.01;
    const auto a = anoesis::test::measureResponseAt(p, lo, r);
    const auto b = anoesis::test::measureResponseAt(p, hi, r);
    double dphi = b.phaseRadians - a.phaseRadians;
    while (dphi > std::numbers::pi)
    {
        dphi -= 2.0 * std::numbers::pi;
    }
    while (dphi < -std::numbers::pi)
    {
        dphi += 2.0 * std::numbers::pi;
    }
    return -dphi * r / (2.0 * std::numbers::pi * (hi - lo));
}

double peakDb(const Buffer& b)
{
    double most = 0.0;
    for (std::size_t c = 0; c < b.numChannels(); ++c)
    {
        for (const float x : b.channel(c))
        {
            most = std::max(most, std::abs(static_cast<double>(x)));
        }
    }
    return 20.0 * std::log10(std::max(most, 1e-30));
}

double rmsDb(const Buffer& b)
{
    double sum = 0.0;
    for (std::size_t c = 0; c < b.numChannels(); ++c)
    {
        for (const float x : b.channel(c))
        {
            sum += static_cast<double>(x) * x;
        }
    }
    const auto n = static_cast<double>(b.numChannels() * b.numSamples());
    return 10.0 * std::log10(std::max(sum / n, 1e-60));
}

double maxDifference(const Buffer& a, const Buffer& b)
{
    double most = 0.0;
    for (std::size_t c = 0; c < a.numChannels(); ++c)
    {
        for (std::size_t i = 0; i < a.numSamples(); ++i)
        {
            most = std::max(most, std::abs(static_cast<double>(a.channel(c)[i]) - b.channel(c)[i]));
        }
    }
    return most;
}

/// The amplitude of the `hz` component of x over [from, from + length), by
/// least squares on a sine and a cosine.
double localAmplitude(std::span<const float> x, std::size_t from, std::size_t length, double hz, double r)
{
    double ss = 0.0;
    double cc = 0.0;
    double sc = 0.0;
    double xs = 0.0;
    double xc = 0.0;
    for (std::size_t i = from; i < from + length; ++i)
    {
        const double w = 2.0 * std::numbers::pi * hz * static_cast<double>(i) / r;
        const double s = std::sin(w);
        const double c = std::cos(w);
        ss += s * s;
        cc += c * c;
        sc += s * c;
        xs += x[i] * s;
        xc += x[i] * c;
    }
    const double det = (ss * cc) - (sc * sc);
    const double a = ((xs * cc) - (xc * sc)) / det;
    const double b = ((xc * ss) - (xs * sc)) / det;
    return std::hypot(a, b);
}

/// Each effect's knobs at their loudest, by its own stage-1 tables.
void configureHot(ch::Chain& chain)
{
    ch::configureKnobs(chain);
    chain.distortion().setAmountImmediately(10.0f);
    chain.distortion().setDryWetImmediately(1.0f);
    chain.phaser().setFeedbackImmediately(1.0f);
    chain.chorus().setDelayImmediately(3.0f);
    chain.chorus().setFeedbackImmediately(1.0f);
    chain.eq().setBassImmediately(15.0f);
    chain.eq().setTrebleImmediately(15.0f);
    chain.reverb().setSizeImmediately(1.0f);
    chain.reverb().setDryWetImmediately(0.5f);
    chain.delay().setFeedbackImmediately(1.0f);
    chain.delay().setDryWetImmediately(0.5f);
    chain.compressor().setThresholdDbImmediately(-10.0f);
    chain.compressor().setRatioImmediately(100.0f);
}

/// Long tails: every feedback at its top, the largest reverb.
void configureLong(ch::Chain& chain)
{
    ch::configureKnobs(chain);
    chain.phaser().setFeedbackImmediately(1.0f);
    chain.chorus().setDelayImmediately(40.0f);
    chain.chorus().setFeedbackImmediately(1.0f);
    chain.reverb().setSizeImmediately(1.0f);
    chain.delay().setFeedbackImmediately(1.0f);
}

void processStage(ch::Chain& chain, std::size_t i, const anoesis::dsp::AudioBlock& view)
{
    switch (static_cast<ch::Effect>(i))
    {
    case ch::Effect::distortion:
        chain.distortion().process(view);
        break;
    case ch::Effect::phaser:
        chain.phaser().process(view);
        break;
    case ch::Effect::chorus:
        chain.chorus().process(view);
        break;
    case ch::Effect::eq:
        chain.eq().process(view);
        break;
    case ch::Effect::reverb:
        chain.reverb().process(view);
        break;
    case ch::Effect::delay:
        chain.delay().process(view);
        break;
    case ch::Effect::compressor:
        chain.compressor().process(view);
        break;
    }
}

const std::array<std::string, ch::numEffects> names{
    "distortion", "phaser", "chorus", "EQ", "reverb", "delay", "compressor",
};

/// Seconds from the end of a 1 s probe until isAtRest(), in host blocks;
/// `cap` if never.
double secondsToRest(ch::Chain& chain, double cap)
{
    static_cast<void>(ch::render(chain, ch::probe(static_cast<std::size_t>(rate), rate), hostBlock));
    Buffer quiet{2, hostBlock};
    std::size_t blocks = 0;
    const auto most = static_cast<std::size_t>(cap * rate / static_cast<double>(hostBlock));
    while (!chain.isAtRest() && blocks < most)
    {
        quiet.block().clear();
        chain.process(quiet.block());
        ++blocks;
    }
    return static_cast<double>(blocks * hostBlock) / rate;
}

} // namespace

TEST_CASE("Chain report", "[.][chain-report]")
{
    const ch::Settings defaults;

    // ---------------------------------------------------------------- 1
    std::cout << "\n### 1. Latency: the oversampled effects at Dry/Wet 0 (each its round trip), samples at 48 kHz: "
                 "latencySamples(), the phase delay at 100 Hz, and the group delay across the band; then ms at "
                 "three rates\n\n"
              << "| On | latencySamples() | phase delay 100 Hz | group 1 kHz | 5 kHz | 10 kHz | 15 kHz | 19 kHz | "
                 "ms at 44.1 | 48 | 96 kHz |\n|---|---|---|---|---|---|---|---|---|---|---|\n";
    for (const auto& [name, on] : combos())
    {
        ch::Chain chain;
        for (std::size_t i = 0; i < ch::numOversampled; ++i)
        {
            chain.setEnabledImmediately(static_cast<ch::Effect>(i), on[i]);
        }
        chain.prepare(specAt(rate));
        const double lat = chain.latencySamples();
        const auto p = roundTrips(defaults, on, rate);
        std::cout << "| " << name << " | " << fixed(lat, 2) << " | " << fixed(phaseDelay(p, 100.0, rate), 2) << " |";
        for (const double hz : {1000.0, 5000.0, 10000.0, 15000.0, 19000.0})
        {
            std::cout << " " << fixed(groupDelay(p, hz, rate), 2) << " |";
        }
        for (const double r : {44100.0, 48000.0, 96000.0})
        {
            std::cout << " " << fixed(1000.0 * lat / r, 3) << " |";
        }
        std::cout << "\n";
    }

    // ---------------------------------------------------------------- 2
    std::cout << "\n### 2. The domains: the distortion, the phaser and the chorus on (the prototypes at Settings{} "
                 "but their factor). Latency (samples, 48 kHz); a linear setting's magnitude and group delay "
                 "against separate (the distortion at Dry/Wet 0, the phaser's LFO Gain 0, the chorus's Depth 0, "
                 "both at Dry/Wet 50%); and Overdrive at Amount 5 on a -6 dBFS 1.5 kHz sine, everything but the "
                 "harmonics re them\n\n"
              << "| Domains | latency | max magnitude difference 20 Hz-20 kHz, dB | group delay difference at 10 kHz, "
                 "samples | at 18 kHz | non-harmonic re harmonics, dB |\n|---|---|---|---|---|---|\n";
    {
        const auto frontProcess = [](ch::Domains d, bool linear)
        {
            return anoesis::test::MonoProcess{[d, linear](std::span<const float> in)
                                              {
                                                  ch::Front front{d};
                                                  ch::configureFrontKnobs(front);
                                                  if (linear)
                                                  {
                                                      front.distortion().setDryWetImmediately(0.0f);
                                                      front.phaser().setLfoGain(0.0f);
                                                      front.chorus().setDepthImmediately(0.0f);
                                                  }
                                                  else
                                                  {
                                                      front.distortion().setAmountImmediately(5.0f);
                                                      front.distortion().setDryWetImmediately(1.0f);
                                                      front.phaser().setLfoGain(0.0f);
                                                      front.chorus().setDepthImmediately(0.0f);
                                                  }
                                                  for (std::size_t i = 0; i < ch::numOversampled; ++i)
                                                  {
                                                      front.setEnabledImmediately(static_cast<ch::Effect>(i), true);
                                                  }
                                                  front.prepare(specAt(rate));
                                                  auto out = ch::render(front, stereo(in), hostBlock);
                                                  return std::vector<float>(out.channel(0).begin(),
                                                                            out.channel(0).end());
                                              }};
        };
        constexpr std::size_t fftSize = 16384;
        const auto reference =
            anoesis::test::impulseResponseSpectrum(frontProcess(ch::Domains::separate, true), fftSize);
        const auto refProcess = frontProcess(ch::Domains::separate, true);
        const std::vector<std::pair<std::string, ch::Domains>> rows{
            {"separate (as built)", ch::Domains::separate},
            {"phaser + chorus share 2x", ch::Domains::sharedPhaserChorus},
            {"all three share 4x", ch::Domains::sharedThree},
        };
        for (const auto& [name, d] : rows)
        {
            ch::Front front{d};
            for (std::size_t i = 0; i < ch::numOversampled; ++i)
            {
                front.setEnabledImmediately(static_cast<ch::Effect>(i), true);
            }
            front.prepare(specAt(rate));
            const auto linear = frontProcess(d, true);
            const auto spectrum = anoesis::test::impulseResponseSpectrum(linear, fftSize);
            double most = 0.0;
            for (std::size_t k = 1; k < spectrum.size(); ++k)
            {
                const double hz = static_cast<double>(k) * rate / static_cast<double>(fftSize);
                if (hz < 20.0 || hz > 20000.0)
                {
                    continue;
                }
                const double diff = 20.0 * std::log10(std::abs(spectrum[k]) / std::abs(reference[k]));
                most = std::max(most, std::abs(diff));
            }
            const double g10 = groupDelay(linear, 10000.0, rate) - groupDelay(refProcess, 10000.0, rate);
            const double g18 = groupDelay(linear, 18000.0, rate) - groupDelay(refProcess, 18000.0, rate);

            constexpr std::size_t n = 65536;
            const double f0 = anoesis::test::coherentFrequency(1500.0, rate, n);
            const auto tone = anoesis::test::sine(f0, rate, n + 8192, 0.5);
            const auto out = frontProcess(d, false)(tone);
            const auto window = anoesis::test::blackmanHarrisWindow(n);
            const auto alias =
                anoesis::test::measureAliasing(std::span<const float>(out).subspan(8192, n), f0, rate, window, 20000.0);
            std::cout << "| " << name << " | " << fixed(front.latencySamples(), 2) << " | " << sci(most) << " | "
                      << fixed(g10, 2) << " | " << fixed(g18, 2) << " | " << fixed(alias.aliasToSignalDb, 1) << " |\n";
        }
    }

    // ---------------------------------------------------------------- 3
    std::cout << "\n### 3. What is reported: each latency candidate's report (samples) against the chain's delay "
                 "measured at 1 kHz (48 kHz; the oversampled effects at Dry/Wet 0), and whether every effect off "
                 "is the input to the bit\n\n"
              << "| Latency | On | reported | measured at 1 kHz | error |\n|---|---|---|---|---|\n";
    const std::vector<std::pair<std::string, ch::Latency>> modes{
        {"unreported", ch::Latency::unreported},
        {"current", ch::Latency::current},
        {"constant", ch::Latency::constant},
    };
    for (const auto& [mode, latency] : modes)
    {
        for (const auto& [name, on] : combos())
        {
            if (name == "phaser" || name == "chorus")
            {
                continue;
            }
            const ch::Settings s{.latency = latency};
            ch::Chain chain{s};
            for (std::size_t i = 0; i < ch::numOversampled; ++i)
            {
                chain.setEnabledImmediately(static_cast<ch::Effect>(i), on[i]);
            }
            chain.prepare(specAt(rate));
            const double measured = phaseDelay(roundTrips(s, on, rate), 1000.0, rate);
            const auto reported = static_cast<double>(chain.reportedLatencySamples());
            std::cout << "| " << mode << " | " << name << " | " << fixed(reported, 0) << " | " << fixed(measured, 2)
                      << " | " << fixed(reported - measured, 2) << " |\n";
        }
    }
    for (const auto& [mode, latency] : modes)
    {
        ch::Chain chain{{.latency = latency}};
        chain.prepare(specAt(rate));
        const auto x = ch::probe(9600, rate);
        std::cout << "\nEvery effect off, " << mode << ": the input to the bit: "
                  << (anoesis::test::bitIdentical(ch::render(chain, x, hostBlock), x) ? "yes" : "no");
    }
    std::cout << "\n\nThe distortion switched on at Dry/Wet 0 during a -6 dBFS sine: the level 5 ms in (the 10 ms "
                 "crossfade's middle) re the steady level, dB, 96 samples around it\n\n"
              << "| Latency | 1 kHz | 5.58 kHz | 10 kHz | 15 kHz | 19 kHz |\n|---|---|---|---|---|---|\n";
    for (const auto& [mode, latency] : modes)
    {
        if (latency == ch::Latency::current)
        {
            continue; // the same switch as unreported
        }
        std::cout << "| " << mode << " |";
        for (const double hz : {1000.0, 5580.0, 10000.0, 15000.0, 19000.0})
        {
            constexpr std::size_t n = 24000;
            constexpr std::size_t at = 12000;
            const auto tone = anoesis::test::sine(hz, rate, n, 0.5);
            ch::Chain chain{{.latency = latency}};
            chain.distortion().setDryWetImmediately(0.0f);
            chain.prepare(specAt(rate));
            const std::vector<ch::Event<ch::Chain>> on{
                {.at = at, .apply = [](ch::Chain& c) { c.setEnabled(ch::Effect::distortion, true); }},
            };
            const auto out = ch::render(chain, stereo(tone), hostBlock, on);
            const double mid = localAmplitude(out.channel(0), at + 240 - 48, 96, hz, rate);
            const double steady = localAmplitude(out.channel(0), at + 4000, 960, hz, rate);
            std::cout << " " << fixed(20.0 * std::log10(mid / steady), 2) << " |";
        }
        std::cout << "\n";
    }

    // ---------------------------------------------------------------- 4
    std::cout << "\n### 4. Levels through the chain: a 110 Hz saw at -3.4 dBFS (the init patch's peak) for 2 s, "
                 "then 2 s of silence; the peak and RMS (dBFS) after each stage, every effect on\n\n"
              << "| After | moderate: peak | RMS | hot: peak | RMS |\n|---|---|---|---|---|\n";
    {
        constexpr std::size_t n = 192000;
        Buffer saw{2, n};
        double phase = 0.0;
        for (std::size_t i = 0; i < n / 2; ++i)
        {
            const auto v = static_cast<float>(0.676 * ((2.0 * phase) - 1.0));
            saw.channel(0)[i] = v;
            saw.channel(1)[i] = v;
            phase += 110.0 / static_cast<double>(rate);
            phase -= std::floor(phase);
        }
        std::array<std::array<double, 4>, ch::numEffects + 1> levels{};
        for (std::size_t hot = 0; hot < 2; ++hot)
        {
            ch::Chain chain;
            ch::allOn(chain);
            if (hot == 1)
            {
                configureHot(chain);
            }
            chain.prepare(specAt(rate));
            auto b = saw;
            levels[0][2 * hot] = peakDb(b);
            levels[0][(2 * hot) + 1] = rmsDb(b);
            for (std::size_t stage = 0; stage < ch::numEffects; ++stage)
            {
                for (std::size_t pos = 0; pos < n; pos += hostBlock)
                {
                    processStage(chain, stage, b.block().subBlock(pos, hostBlock));
                }
                levels[stage + 1][2 * hot] = peakDb(b);
                levels[stage + 1][(2 * hot) + 1] = rmsDb(b);
            }
        }
        for (std::size_t row = 0; row <= ch::numEffects; ++row)
        {
            std::cout << "| " << (row == 0 ? std::string{"the input"} : names[row - 1]) << " |";
            for (const double v : levels[row])
            {
                std::cout << " " << fixed(v, 1) << " |";
            }
            std::cout << "\n";
        }
    }

    // ---------------------------------------------------------------- 5
    std::cout << "\n### 5. At rest: seconds from the end of a 1 s signal until isAtRest() (512-sample blocks, "
                 "48 kHz), each effect alone and the chain, the moderate knobs and long tails (every feedback at "
                 "its top, Size 10, the chorus at 40 ms)\n\n"
              << "| On | moderate | long tails |\n|---|---|---|\n";
    for (std::size_t e = 0; e <= ch::numEffects; ++e)
    {
        std::cout << "| " << (e == ch::numEffects ? std::string{"the chain"} : names[e]) << " |";
        for (int longTails = 0; longTails < 2; ++longTails)
        {
            ch::Chain chain;
            if (longTails == 1)
            {
                configureLong(chain);
            }
            else
            {
                ch::configureKnobs(chain);
            }
            for (std::size_t i = 0; i < ch::numEffects; ++i)
            {
                chain.setEnabledImmediately(static_cast<ch::Effect>(i), e == ch::numEffects || i == e);
            }
            chain.prepare(specAt(rate));
            const double t = secondsToRest(chain, 400.0);
            std::cout << " " << (t >= 400.0 ? std::string{"> 400"} : fixed(t, 1)) << " |";
        }
        std::cout << "\n";
    }

    // ---------------------------------------------------------------- 6
    std::cout << "\n### 6. The flush across blocks: a 1 s probe with 0.625 s of silence in its middle, each effect "
                 "alone (the moderate knobs), host blocks of 37 and of 1 against 4096: the largest difference, and "
                 "the first sample that differs\n\n"
              << "| On | max difference, 37 | 1 | first differing sample (37) | where it flushes |\n"
                 "|---|---|---|---|---|\n";
    {
        const auto x = ch::probe(48000, rate, 30000);
        const std::array<std::string, ch::numEffects> where{
            "the Oversampler, every 64 samples",
            "the Oversampler and its stages, every 64 samples",
            "the Oversampler, every 64 samples; its lines, every write",
            "its shelves, every 64 samples",
            "every write and state",
            "every write and state",
            "every sample",
        };
        for (std::size_t e = 0; e < ch::numEffects; ++e)
        {
            const auto at = [&](std::size_t block)
            {
                ch::Chain chain;
                ch::configureKnobs(chain);
                chain.setEnabledImmediately(static_cast<ch::Effect>(e), true);
                chain.prepare(specAt(rate));
                return ch::render(chain, x, block);
            };
            const auto reference = at(4096);
            const auto b37 = at(37);
            std::size_t first = x.numSamples();
            for (std::size_t c = 0; c < 2; ++c)
            {
                for (std::size_t i = 0; i < x.numSamples(); ++i)
                {
                    if (std::abs(static_cast<double>(reference.channel(c)[i]) - b37.channel(c)[i]) > 0.0)
                    {
                        first = std::min(first, i);
                    }
                }
            }
            std::cout << "| " << names[e] << " | " << sci(maxDifference(reference, b37)) << " | "
                      << sci(maxDifference(reference, at(1))) << " | "
                      << (first < x.numSamples() ? std::to_string(first) : std::string{"-"}) << " | " << where[e]
                      << " |\n";
        }
    }

    // ---------------------------------------------------------------- 7
    std::cout << "\n### 7. Skipping at rest: the phaser alone (Feedback 0, its LFO at 0.7 Hz), the probe of table 6; "
                 "the largest difference between host blocks of 37 and 4096, and the samples skipped\n\n"
              << "| Silence | max difference | skipped at 37 | at 4096 |\n|---|---|---|---|\n";
    {
        const auto x = ch::probe(48000, rate, 30000);
        const std::vector<std::pair<std::string, ch::Silence>> rows{
            {"process", ch::Silence::process},
            {"skip at rest", ch::Silence::skipAtRest},
        };
        for (const auto& [name, silence] : rows)
        {
            const auto at = [&](std::size_t block, std::size_t& skipped)
            {
                ch::Chain chain{{.silence = silence}};
                ch::configureKnobs(chain);
                chain.phaser().setFeedbackImmediately(0.0f);
                chain.setEnabledImmediately(ch::Effect::phaser, true);
                chain.prepare(specAt(rate));
                auto b = x;
                skipped = 0;
                for (std::size_t pos = 0; pos < b.numSamples(); pos += block)
                {
                    const auto view = b.block().subBlock(pos, block);
                    if (silence == ch::Silence::skipAtRest && chain.phaser().isAtRest() && ch::isSilent(view))
                    {
                        skipped += view.numSamples();
                    }
                    chain.process(view);
                }
                return b;
            };
            std::size_t s37 = 0;
            std::size_t s4096 = 0;
            const auto a = at(37, s37);
            const auto b = at(4096, s4096);
            std::cout << "| " << name << " | " << sci(maxDifference(a, b)) << " | " << s37 << " | " << s4096 << " |\n";
        }
    }
    std::cout << "\n";
}
