// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "fingerprint.hpp"

#include <anoesis/test/fft.hpp>
#include <anoesis/test/window.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace anoesis::test::render
{

namespace
{

constexpr auto& edges = Fingerprint::upperEdgesHz;

std::size_t bandOf(double hz)
{
    std::size_t b = 0;
    while (b < edges.size() && hz >= edges[b])
    {
        ++b;
    }
    return b;
}

constexpr std::string_view header = "fingerprint v1";

} // namespace

Fingerprint fingerprintOf(const Buffer& audio, double sampleRate)
{
    constexpr auto n = Fingerprint::window;
    Fingerprint f;
    f.sampleRate = sampleRate;
    f.channels = audio.numChannels();
    f.windows = (audio.numSamples() + n - 1) / n;
    f.levels.assign(f.windows * f.channels * Fingerprint::bands, Fingerprint::floorDb);
    const auto hann = hannWindow(n);
    // A full-scale sine's power through the window, summed over its two bins
    // (and their neighbours): 0 dB.
    double windowPower = 0.0;
    for (const double w : hann.samples)
    {
        windowPower += w * w;
    }
    const double fullScale = 0.5 * windowPower * static_cast<double>(n);
    std::vector<double> frame(n);
    for (std::size_t w = 0; w < f.windows; ++w)
    {
        for (std::size_t c = 0; c < f.channels; ++c)
        {
            const auto samples = audio.channel(c);
            for (std::size_t i = 0; i < n; ++i)
            {
                const auto at = (w * n) + i;
                frame[i] = at < samples.size() ? hann.samples[i] * static_cast<double>(samples[at]) : 0.0;
            }
            const auto spectrum = realFft(frame);
            std::array<double, Fingerprint::bands> power{};
            for (std::size_t k = 0; k < spectrum.size(); ++k)
            {
                const double hz = static_cast<double>(k) * sampleRate / static_cast<double>(n);
                // The one-sided spectrum: every bin but DC and Nyquist counts twice.
                const double weight = (k == 0 || k == n / 2) ? 1.0 : 2.0;
                power[bandOf(hz)] += weight * std::norm(spectrum[k]);
            }
            for (std::size_t b = 0; b < Fingerprint::bands; ++b)
            {
                const double db = 10.0 * std::log10(std::max(power[b] / fullScale, 1e-300));
                f.levels[(((w * f.channels) + c) * Fingerprint::bands) + b] = std::max(db, Fingerprint::floorDb);
            }
        }
    }
    return f;
}

double maxDeviationDb(const Fingerprint& a, const Fingerprint& b)
{
    return largestDeviation(a, b).db;
}

Deviation largestDeviation(const Fingerprint& a, const Fingerprint& b)
{
    Deviation worst;
    if (a.channels != b.channels || a.windows != b.windows || a.levels.size() != b.levels.size())
    {
        worst.db = std::numeric_limits<double>::infinity();
        return worst;
    }
    std::size_t at = 0;
    for (std::size_t i = 0; i < a.levels.size(); ++i)
    {
        const double d = std::abs(a.levels[i] - b.levels[i]);
        if (d > worst.db)
        {
            worst.db = d;
            at = i;
        }
    }
    worst.band = at % Fingerprint::bands;
    worst.channel = (at / Fingerprint::bands) % std::max<std::size_t>(a.channels, 1);
    worst.window = at / (Fingerprint::bands * std::max<std::size_t>(a.channels, 1));
    return worst;
}

std::string toText(const Fingerprint& f, int decimals)
{
    std::ostringstream out;
    out << header << " rate " << f.sampleRate << " channels " << f.channels << " windows " << f.windows << '\n';
    out.setf(std::ios::fixed);
    out.precision(decimals);
    for (std::size_t w = 0; w < f.windows; ++w)
    {
        for (std::size_t c = 0; c < f.channels; ++c)
        {
            for (std::size_t b = 0; b < Fingerprint::bands; ++b)
            {
                out << (c + b == 0 ? "" : " ") << f.levels[(((w * f.channels) + c) * Fingerprint::bands) + b];
            }
        }
        out << '\n';
    }
    return out.str();
}

std::optional<Fingerprint> fromText(std::string_view text)
{
    std::istringstream in{std::string{text}};
    std::string magic;
    std::string version;
    std::string rateWord;
    std::string channelsWord;
    std::string windowsWord;
    Fingerprint f;
    if (!(in >> magic >> version >> rateWord >> f.sampleRate >> channelsWord >> f.channels >> windowsWord >>
          f.windows) ||
        magic + " " + version != header || rateWord != "rate" || channelsWord != "channels" || windowsWord != "windows")
    {
        return std::nullopt;
    }
    f.levels.resize(f.windows * f.channels * Fingerprint::bands);
    for (double& level : f.levels)
    {
        if (!(in >> level))
        {
            return std::nullopt;
        }
    }
    return f;
}

} // namespace anoesis::test::render
