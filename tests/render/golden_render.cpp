// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "golden_render.hpp"

#include "fingerprint.hpp"
#include "sha256.hpp"

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace anoesis::test::render
{

namespace
{

namespace fs = std::filesystem;

/// Decimals kept in a fingerprint file: 0.0005 dB of rounding, a hundredth of
/// the tolerance.
constexpr int fingerprintDecimals = 3;

std::optional<std::string> readFile(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    if (!in)
    {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

bool writeFile(const fs::path& path, const std::string& text)
{
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out << text;
    return static_cast<bool>(out);
}

std::string trimmed(const std::string& text)
{
    const auto end = text.find_last_not_of(" \t\r\n");
    return end == std::string::npos ? std::string{} : text.substr(0, end + 1);
}

std::string bandName(std::size_t band, double sampleRate)
{
    const auto& edges = Fingerprint::upperEdgesHz;
    const double low = band == 0 ? 0.0 : edges[band - 1];
    const double high = band < edges.size() ? edges[band] : sampleRate / 2.0;
    std::ostringstream out;
    out << low << '-' << high << " Hz";
    return out.str();
}

/// "window 2 (from 0.085 s), channel 1, band 3 (600-1200 Hz)"
std::string placeOf(const Deviation& d, double sampleRate)
{
    std::ostringstream out;
    out << "window " << d.window << " (from " << std::fixed;
    out.precision(3);
    out << static_cast<double>(d.window * Fingerprint::window) / sampleRate << " s), channel " << d.channel << ", band "
        << d.band << " (" << bandName(d.band, sampleRate) << ')';
    return out.str();
}

std::string shapeOf(const Fingerprint& f)
{
    std::ostringstream out;
    out << f.channels << " channels x " << f.windows << " windows at " << f.sampleRate << " Hz";
    return out.str();
}

GoldenRenderResult recordGolden(const RenderCase& c, const std::string& hash, const Fingerprint& print,
                                const GoldenRenderOptions& options)
{
    GoldenRenderResult r;
    if (!options.checkHash)
    {
        r.message = "Golden renders are recorded only on Apple Clang for arm64, where their hashes are checked: a "
                    "hash recorded here would hold only here. Nothing was written.";
        return r;
    }
    const auto hashPath = options.goldenDirectory / (c.name + ".sha256");
    const auto printPath = options.goldenDirectory / (c.name + ".fingerprint");
    bool written = writeFile(hashPath, hash + "\n");
    if (c.hashOnly)
    {
        std::error_code error;
        fs::remove(printPath, error);
    }
    else
    {
        written = writeFile(printPath, toText(print, fingerprintDecimals)) && written;
    }
    r.passed = written;
    r.message = (written ? "Recorded " : "Could not write ") + hashPath.string() +
                (c.hashOnly ? std::string{} : " and " + printPath.string()) + ".";
    return r;
}

} // namespace

GoldenRenderResult checkGoldenRender(const RenderCase& c, const Buffer& audio, double sampleRate,
                                     const GoldenRenderOptions& options)
{
    const auto hash = hashOf(audio);
    const auto print = fingerprintOf(audio, sampleRate);
    if (options.update)
    {
        return recordGolden(c, hash, print, options);
    }

    GoldenRenderResult r;
    std::vector<std::string> failures;
    std::string note;
    const auto hashPath = options.goldenDirectory / (c.name + ".sha256");
    const auto printPath = options.goldenDirectory / (c.name + ".fingerprint");

    if (options.checkHash)
    {
        r.hashCompared = true;
        const auto kept = readFile(hashPath);
        if (!kept)
        {
            failures.push_back("No golden hash at " + hashPath.string() + ".");
        }
        else if (trimmed(*kept) != hash)
        {
            failures.push_back("The hash differs from " + hashPath.string() + ": expected " + trimmed(*kept) +
                               ", got " + hash + ". Here any change at all fails.");
        }
    }

    if (!c.hashOnly)
    {
        r.fingerprintCompared = true;
        const auto text = readFile(printPath);
        const auto kept = text ? fromText(*text) : std::nullopt;
        if (!text)
        {
            failures.push_back("No golden fingerprint at " + printPath.string() + ".");
        }
        else if (!kept)
        {
            failures.push_back("Can't read the fingerprint in " + printPath.string() + ".");
        }
        else
        {
            auto d = largestDeviation(print, *kept);
            if (std::lround(kept->sampleRate) != std::lround(sampleRate))
            {
                d.db = INFINITY;
            }
            r.fingerprintDb = d.db;
            std::ostringstream out;
            out << std::fixed;
            out.precision(4);
            if (std::isinf(d.db))
            {
                out << "The fingerprint's shape differs from " << printPath.string() << ": expected " << shapeOf(*kept)
                    << ", got " << shapeOf(print) << '.';
                failures.push_back(out.str());
            }
            else if (d.db > options.toleranceDb)
            {
                out << "The fingerprint differs from " << printPath.string() << " by " << d.db << " dB (tolerance "
                    << options.toleranceDb << " dB), most at " << placeOf(d, sampleRate) << '.';
                failures.push_back(out.str());
            }
            else
            {
                out << "The fingerprint is within " << d.db << " dB of " << printPath.string() << '.';
                note = out.str();
            }
        }
    }

    if (failures.empty())
    {
        r.passed = true;
        if (!r.hashCompared && !r.fingerprintCompared)
        {
            r.message = c.name + " is not compared here: it is checked by its hash alone, and hashes are checked "
                                 "only on Apple Clang for arm64.";
        }
        else
        {
            r.message = (r.hashCompared ? "The hash matches " + hashPath.string() + ". " : std::string{}) + note;
        }
        return r;
    }

    const auto out = options.outputDirectory;
    static_cast<void>(writeWav(out / (c.name + ".wav"), audio, sampleRate));
    static_cast<void>(writeFile(out / (c.name + ".sha256"), hash + "\n"));
    if (!c.hashOnly)
    {
        static_cast<void>(writeFile(out / (c.name + ".fingerprint"), toText(print, fingerprintDecimals)));
    }
    for (const auto& f : failures)
    {
        r.message += f + " ";
    }
    r.message += "The render, its hash and its fingerprint are in " + out.string() +
                 ". If the change is intended, listen to it, re-record with ANOESIS_UPDATE_GOLDEN=1 on Apple Clang "
                 "for arm64, and commit the files with a message saying why.";
    return r;
}

} // namespace anoesis::test::render
