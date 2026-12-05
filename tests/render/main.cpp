// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// anoesis_render: renders the reference cases through the library's engine
// and compares renders (M1.8 task 6, stage 1; docs/dsp/golden-renders.md).
//
//   anoesis_render list
//   anoesis_render render <case|all> <dir> [--block N] [--rate HZ] [--factor N]
//       writes <dir>/<case>.wav (32-bit float) and prints each render's SHA-256
//   anoesis_render compare <dirA> <dirB>
//       compares every <case>.wav in both: the bits, the difference and the
//       fingerprint; exits 1 if any differ
//   anoesis_render bench <patch|list> [--factor N] [--notes K] [--seconds S]
//       plays a benchmark patch (bench_patches.hpp; M1.8 task 7) block after
//       block for S seconds of wall time (default 10), for a profiler to
//       sample, and prints the mean µs a block of 512 at 48 kHz. A patch
//       name may add ", <ablation>" (bench list shows every patch's).
//
// Not shipped. Any host block renders the same bits (the engine's invariant).

#include "bench_patches.hpp"
#include "fingerprint.hpp"
#include "render.hpp"
#include "render_case.hpp"
#include "sha256.hpp"

#include <anoesis/test/golden.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace anoesis::test;
using namespace anoesis::test::render;

namespace
{

int usage()
{
    std::cerr << "usage: anoesis_render list\n"
                 "       anoesis_render render <case|all> <dir> [--block N] [--rate HZ] [--factor N]\n"
                 "       anoesis_render compare <dirA> <dirB>\n"
                 "       anoesis_render bench <patch|list> [--factor N] [--notes K] [--seconds S]\n";
    return 2;
}

/// The whole of `text` as a number. (std::from_chars for double needs
/// macOS 26.)
template <typename T>
std::optional<T> number(std::string_view text)
{
    std::istringstream in{std::string{text}};
    T value{};
    if (!(in >> value) || in.peek() != std::char_traits<char>::eof())
    {
        return std::nullopt;
    }
    return value;
}

int list(std::span<const RenderCase> cases)
{
    for (const auto& c : cases)
    {
        std::cout << std::left << std::setw(20) << c.name << ' ' << c.about << '\n';
    }
    return 0;
}

int renderCases(std::span<const RenderCase> cases, std::span<const std::string_view> args)
{
    if (args.size() < 2)
    {
        return usage();
    }
    RenderOptions options;
    for (std::size_t i = 2; i + 1 < args.size(); i += 2)
    {
        if (args[i] == "--block")
        {
            options.hostBlock = number<std::size_t>(args[i + 1]).value_or(0);
        }
        else if (args[i] == "--rate")
        {
            options.sampleRate = number<double>(args[i + 1]);
        }
        else if (args[i] == "--factor")
        {
            options.oversampling = number<std::size_t>(args[i + 1]);
        }
        else
        {
            return usage();
        }
    }
    if (options.hostBlock == 0)
    {
        return usage();
    }
    const fs::path dir{args[1]};
    bool any = false;
    for (const auto& c : cases)
    {
        if (args[0] != "all" && args[0] != c.name)
        {
            continue;
        }
        any = true;
        const auto start = std::chrono::steady_clock::now();
        const auto r = renderCase(c, options);
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - start;
        if (!writeWav(dir / (c.name + ".wav"), r.audio, r.sampleRate))
        {
            std::cerr << "could not write " << (dir / (c.name + ".wav")).string() << '\n';
            return 1;
        }
        float peak = 0.0f;
        for (std::size_t ch = 0; ch < r.audio.numChannels(); ++ch)
        {
            for (const float x : r.audio.channel(ch))
            {
                peak = std::max(peak, std::abs(x));
            }
        }
        std::cout << hashOf(r.audio) << "  " << std::left << std::setw(20) << c.name << std::right << std::fixed
                  << std::setprecision(1) << std::setw(7) << 20.0 * std::log10(std::max(peak, 1e-30f)) << " dBFS "
                  << std::setprecision(2) << std::setw(7) << took.count() << " s"
                  << (r.guard + r.dropped == 0 ? "" : "  (guard or dropped!)") << (r.atRest ? "  at rest" : "") << '\n';
    }
    if (!any)
    {
        std::cerr << "no case named " << args[0] << '\n';
        return 2;
    }
    return 0;
}

int compareDirs(std::span<const RenderCase> cases, std::span<const std::string_view> args)
{
    if (args.size() != 2)
    {
        return usage();
    }
    const fs::path a{args[0]};
    const fs::path b{args[1]};
    std::cout << "| Case | Identical | Differing | First | Max ulps | Max abs | Difference dB | Worst 10 ms dB | "
                 "Fingerprint dB |\n|---|---|---:|---:|---:|---:|---:|---:|---:|\n";
    int status = 0;
    for (const auto& c : cases)
    {
        const auto x = readWav(a / (c.name + ".wav"));
        const auto y = readWav(b / (c.name + ".wav"));
        if (!x || !y)
        {
            continue;
        }
        const auto d = compare(x->buffer, y->buffer, y->sampleRate);
        status = d.identical ? status : 1;
        std::cout << "| " << c.name << " | " << (d.identical ? "yes" : "no") << " | " << d.differing << " | "
                  << (d.identical ? std::string{"-"} : std::to_string(d.firstDiffering)) << " | " << d.maxUlps << " | "
                  << std::scientific << std::setprecision(2) << d.maxAbs << " | " << std::fixed << std::setprecision(1)
                  << d.differenceDb << " | " << d.worstWindowDb << " | " << std::setprecision(4) << d.fingerprintDb
                  << " |\n";
    }
    return status;
}

int benchPatch(std::span<const std::string_view> args)
{
    if (args.empty())
    {
        return usage();
    }
    auto patches = benchmarkPatches();
    const auto count = patches.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        auto variants = ablations(patches[i]);
        patches.insert(patches.end(), variants.begin(), variants.end());
    }
    if (args[0] == "list")
    {
        for (const auto& p : patches)
        {
            std::cout << p.base.name << "\n    " << p.base.about << '\n';
        }
        return 0;
    }
    const auto* patch = findPatch(patches, args[0]);
    if (patch == nullptr)
    {
        std::cerr << "no patch named " << args[0] << '\n';
        return 2;
    }
    BenchSettings settings{.notes = patch->keys.size()};
    double seconds = 10.0;
    for (std::size_t i = 1; i + 1 < args.size(); i += 2)
    {
        if (args[i] == "--factor")
        {
            settings.factor = number<std::size_t>(args[i + 1]).value_or(0);
        }
        else if (args[i] == "--notes")
        {
            settings.notes = number<std::size_t>(args[i + 1]).value_or(0);
        }
        else if (args[i] == "--seconds")
        {
            seconds = number<double>(args[i + 1]).value_or(0.0);
        }
        else
        {
            return usage();
        }
    }
    if (settings.factor == 0 || seconds <= 0.0)
    {
        return usage();
    }
    BenchRun runner{*patch, settings};
    const auto start = std::chrono::steady_clock::now();
    std::size_t blocks = 0;
    float sink = 0.0f;
    std::chrono::duration<double> took{};
    do
    {
        sink += runner.block();
        ++blocks;
        took = std::chrono::steady_clock::now() - start;
    } while (took.count() < seconds);
    const double perBlock = 1e6 * took.count() / static_cast<double>(blocks);
    const double blockLength = 1e6 * static_cast<double>(settings.block) / settings.sampleRate;
    std::cout << patch->base.name << ", " << settings.factor << "x: " << blocks << " blocks, " << std::fixed
              << std::setprecision(1) << perBlock << " us a block, " << (100.0 * perBlock / blockLength)
              << "% of a core (" << runner.activeNotes() << " notes, " << runner.activeVoices() << " voices)"
              << (sink > 1e30f ? " " : "") << '\n';
    return 0;
}

int run(int argc, char** argv)
{
    const std::vector<std::string_view> args(argv + 1,
                                             argv + argc); // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    if (args.empty())
    {
        return usage();
    }
    const auto cases = referenceCases();
    const auto rest = std::span{args}.subspan(1);
    if (args[0] == "list")
    {
        return list(cases);
    }
    if (args[0] == "render")
    {
        return renderCases(cases, rest);
    }
    if (args[0] == "compare")
    {
        return compareDirs(cases, rest);
    }
    if (args[0] == "bench")
    {
        return benchPatch(rest);
    }
    return usage();
}

} // namespace

int main(int argc, char** argv)
{
    try
    {
        return run(argc, argv);
    }
    catch (const std::exception& e)
    {
        std::cerr << "anoesis_render: " << e.what() << '\n';
        return 1;
    }
}
