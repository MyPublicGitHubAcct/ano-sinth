// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The render tool's prototype (M1.8 task 6, stage 1; docs/dsp/
// golden-renders.md): every reference case keeps the engine's invariants, so
// a golden render can be recorded from it at any host block.

#include "render.hpp"
#include "render_case.hpp"

#include "../dsp/support/allocation_counter.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace anoesis::test;
using namespace anoesis::test::render;
using Catch::Matchers::WithinAbs;

namespace
{

/// Renders with every process() call counted for allocations.
struct Counted
{
    Rendered out;
    std::size_t allocations = 0;
};

Counted renderCounted(const RenderCase& c, std::size_t hostBlock)
{
    Counted r;
    std::optional<AllocationCounter> counter;
    RenderOptions options{.hostBlock = hostBlock};
    options.beforeProcess = [&]
    {
        counter.emplace();
    };
    options.afterProcess = [&]
    {
        r.allocations += counter->count();
        counter.reset();
    };
    r.out = renderCase(c, options);
    return r;
}

double peakOf(const Buffer& b)
{
    float peak = 0.0f;
    for (std::size_t c = 0; c < b.numChannels(); ++c)
    {
        for (const float x : b.channel(c))
        {
            peak = std::max(peak, std::abs(x));
        }
    }
    return static_cast<double>(peak);
}

} // namespace

TEST_CASE("Render tool: the reference cases have unique names and say what they cover", "[render]")
{
    const auto cases = referenceCases();
    CHECK(cases.size() >= 20);
    std::set<std::string> names;
    for (const auto& c : cases)
    {
        CAPTURE(c.name);
        CHECK(names.insert(c.name).second);
        CHECK_FALSE(c.about.empty());
        CHECK(c.name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos);
        CHECK(findCase(cases, c.name) == &c);
    }
    CHECK(findCase(cases, "no such case") == nullptr);
}

TEST_CASE("Render tool: a script is sorted by sample, and scales with the rate", "[render]")
{
    RenderCase c;
    c.script = Script{}.note(0.5, 60, 0.25).param(0.1, lib::Param::cutoff, 3.0f).note(0.5, 64, 0.25).done();
    const auto at48 = eventsAt(c, 48000.0);
    REQUIRE(at48.size() == 5);
    CHECK(at48[0].offset == 4800);
    CHECK(at48[1].offset == 24000);
    CHECK(at48[1].midi.number == 60); // the order of a sample's events is kept
    CHECK(at48[2].midi.number == 64);
    CHECK(at48[4].offset == 36000);
    const auto at441 = eventsAt(c, 44100.0);
    CHECK(at441[1].offset == 22050);
}

TEST_CASE("Render tool: every case is audible, unclipped, and allocates nothing", "[render]")
{
    const auto cases = referenceCases();
    REQUIRE_FALSE(cases.empty());
    for (const auto& c : cases)
    {
        CAPTURE(c.name);
        const auto r = renderCounted(c, 512);
        CHECK(r.allocations == 0);
        CHECK(r.out.guard == 0);
        CHECK(r.out.dropped == 0);
        CHECK(r.out.audio.numSamples() == static_cast<std::size_t>(std::llround(c.seconds * c.sampleRate)));
        const double peak = peakOf(r.out.audio);
        CHECK(peak > 0.01); // -40 dBFS
        // Each case's Main Volume puts it near -3 dBFS; the init patch, as the
        // engine is constructed, peaks at +16.2 dBFS (nothing clips: the guard
        // is 0).
        CHECK(peak < (c.name == "init" ? 8.0 : 1.0));
    }
}

TEST_CASE("Render tool: a render doesn't depend on the host's blocks", "[render]")
{
    const auto cases = referenceCases();
    REQUIRE_FALSE(cases.empty());
    for (const auto& c : cases)
    {
        CAPTURE(c.name);
        const auto reference = renderCase(c, {.hostBlock = 512});
        REQUIRE(reference.audio.numSamples() > 0);
        for (const std::size_t block : {std::size_t{37}, std::size_t{4096}})
        {
            CAPTURE(block);
            CHECK(bitIdentical(renderCase(c, {.hostBlock = block}).audio, reference.audio));
        }
    }
}

TEST_CASE("Render tool: a render is the same every time", "[render]")
{
    const auto cases = referenceCases();
    for (const auto* name : {"init", "waveforms", "lfo-lorenz", "arpeggiator"})
    {
        CAPTURE(name);
        const auto* c = findCase(cases, name);
        REQUIRE(c != nullptr);
        CHECK(bitIdentical(renderCase(*c).audio, renderCase(*c).audio));
    }
}

TEST_CASE("Render tool: the rate and the factor can be overridden", "[render]")
{
    const auto cases = referenceCases();
    const auto* c = findCase(cases, "init");
    REQUIRE(c != nullptr);
    const auto at441 = renderCase(*c, {.sampleRate = 44100.0});
    CHECK(at441.audio.numSamples() == static_cast<std::size_t>(std::llround(c->seconds * 44100.0)));
    CHECK_THAT(at441.sampleRate, WithinAbs(44100.0, 0.0));
    const auto at2x = renderCase(*c, {.oversampling = std::size_t{2}});
    CHECK_FALSE(bitIdentical(at2x.audio, renderCase(*c).audio));
}

TEST_CASE("Render tool: a comparison measures the difference", "[render]")
{
    Buffer a{2, 4800};
    for (std::size_t i = 0; i < a.numSamples(); ++i)
    {
        a.channel(0)[i] = std::sin(0.05f * static_cast<float>(i));
        a.channel(1)[i] = 0.5f * a.channel(0)[i];
    }
    const auto same = compare(a, a, 48000.0);
    CHECK(same.identical);
    CHECK(same.differing == 0);
    CHECK_THAT(same.fingerprintDb, WithinAbs(0.0, 0.0));

    auto b = a;
    b.channel(1)[1000] = std::nextafter(b.channel(1)[1000], 2.0f);
    const auto ulp = compare(b, a, 48000.0);
    CHECK_FALSE(ulp.identical);
    CHECK(ulp.differing == 1);
    CHECK(ulp.firstDiffering == 1000);
    CHECK(ulp.maxUlps == 1);

    // Twice as loud: exact in float, so nothing but the gain changes.
    auto c = a;
    for (std::size_t ch = 0; ch < 2; ++ch)
    {
        for (float& x : c.channel(ch))
        {
            x *= 2.0f;
        }
    }
    const auto louder = compare(c, a, 48000.0);
    CHECK_THAT(louder.differenceDb, WithinAbs(0.0, 1e-9));
    CHECK_THAT(louder.worstWindowDb, WithinAbs(0.0, 1e-9));
    CHECK_THAT(louder.fingerprintDb, WithinAbs(6.0206, 1e-4));
}

TEST_CASE("Render tool: only the Lorenz case is checked by its hash alone", "[render]")
{
    // Decided 2026-12-05: a last-bit difference grows in it until no tolerance
    // holds (docs/dsp/golden-renders.md, measurement 2).
    const auto cases = referenceCases();
    std::vector<std::string> hashOnly;
    for (const auto& c : cases)
    {
        if (c.hashOnly)
        {
            hashOnly.push_back(c.name);
        }
    }
    CHECK(hashOnly == std::vector<std::string>{"lfo-lorenz"});
}
