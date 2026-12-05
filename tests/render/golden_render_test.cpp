// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Golden renders (M1.8 task 6, stage 2; docs/dsp/golden-renders.md#the-decision):
// the check, on a short sine in a directory of its own, and then one test per
// reference case against tests/golden/render/, each its own CTest test.

#include "fingerprint.hpp"
#include "golden_render.hpp"
#include "render.hpp"
#include "render_case.hpp"
#include "sha256.hpp"

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/golden.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/interfaces/catch_interfaces_capture.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace fs = std::filesystem;
using namespace anoesis::test;
using namespace anoesis::test::render;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace
{

constexpr double rate = 48000.0;

/// A -6 dBFS sine at 937.5 Hz (whole cycles in a fingerprint's window, in its
/// 600-1200 Hz band), four windows long, both channels.
Buffer sine()
{
    const std::size_t length = std::size_t{4} * Fingerprint::window;
    Buffer b{2, length};
    for (std::size_t c = 0; c < 2; ++c)
    {
        for (std::size_t i = 0; i < length; ++i)
        {
            b.channel(c)[i] =
                static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 937.5 * static_cast<double>(i) / rate));
        }
    }
    return b;
}

/// `b` with window `window` of channel `channel` scaled by `db`.
Buffer withGain(Buffer b, double db, std::size_t window, std::size_t channel)
{
    const auto g = static_cast<float>(std::pow(10.0, db / 20.0));
    for (std::size_t i = window * Fingerprint::window; i < (window + 1) * Fingerprint::window; ++i)
    {
        b.channel(channel)[i] *= g;
    }
    return b;
}

RenderCase unitCase(bool hashOnly = false)
{
    RenderCase c;
    c.name = "unit-sine";
    c.hashOnly = hashOnly;
    return c;
}

/// Golden and output directories of the test's own, emptied.
GoldenRenderOptions freshOptions(std::string_view test, bool checkHash)
{
    const auto root = defaultOutputDirectory() / "render-check-tests" / std::string{test};
    fs::remove_all(root);
    GoldenRenderOptions o;
    o.goldenDirectory = root / "golden";
    o.outputDirectory = root / "output";
    o.update = false;
    o.checkHash = checkHash;
    return o;
}

GoldenRenderResult record(const RenderCase& c, const Buffer& b, GoldenRenderOptions o)
{
    o.update = true;
    o.checkHash = true;
    return checkGoldenRender(c, b, rate, o);
}

GoldenRenderResult check(const RenderCase& c, const Buffer& b, GoldenRenderOptions o, bool checkHash)
{
    o.checkHash = checkHash;
    return checkGoldenRender(c, b, rate, o);
}

std::string readText(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

void writeText(const fs::path& path, const std::string& text)
{
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out << text;
}

bool sameBits(const Buffer& a, const Buffer& b)
{
    if (a.numChannels() != b.numChannels() || a.numSamples() != b.numSamples())
    {
        return false;
    }
    for (std::size_t c = 0; c < a.numChannels(); ++c)
    {
        for (std::size_t i = 0; i < a.numSamples(); ++i)
        {
            if (std::bit_cast<std::uint32_t>(a.channel(c)[i]) != std::bit_cast<std::uint32_t>(b.channel(c)[i]))
            {
                return false;
            }
        }
    }
    return true;
}

} // namespace

TEST_CASE("Golden check: recording writes the hash and the fingerprint, and the same render then passes",
          "[render][golden-check]")
{
    const auto o = freshOptions("record", true);
    const auto c = unitCase();
    const auto b = sine();
    const auto recorded = record(c, b, o);
    INFO(recorded.message);
    REQUIRE(recorded.passed);
    CHECK(readText(o.goldenDirectory / "unit-sine.sha256") == hashOf(b) + "\n");
    const auto kept = fromText(readText(o.goldenDirectory / "unit-sine.fingerprint"));
    REQUIRE(kept.has_value());
    CHECK(maxDeviationDb(kept.value_or(Fingerprint{}), fingerprintOf(b, rate)) <= 0.0005 + 1e-9); // three decimals

    for (const bool checkHash : {true, false})
    {
        CAPTURE(checkHash);
        const auto r = check(c, b, o, checkHash);
        INFO(r.message);
        CHECK(r.passed);
        CHECK(r.hashCompared == checkHash);
        CHECK(r.fingerprintCompared);
        CHECK(r.fingerprintDb <= 0.0005 + 1e-9);
    }
    CHECK_FALSE(fs::exists(o.outputDirectory)); // nothing written on a pass
}

TEST_CASE("Golden check: recording is refused where hashes aren't checked", "[render][golden-check]")
{
    auto o = freshOptions("refused", false);
    o.update = true;
    const auto r = checkGoldenRender(unitCase(), sine(), rate, o);
    CHECK_FALSE(r.passed);
    CHECK_THAT(r.message, ContainsSubstring("Apple Clang"));
    CHECK_FALSE(fs::exists(o.goldenDirectory));
}

TEST_CASE("Golden check: a missing golden file fails and writes the render for listening", "[render][golden-check]")
{
    for (const bool checkHash : {true, false})
    {
        CAPTURE(checkHash);
        const auto o = freshOptions("missing", checkHash);
        const auto b = sine();
        const auto r = checkGoldenRender(unitCase(), b, rate, o);
        CHECK_FALSE(r.passed);
        CHECK_THAT(r.message, ContainsSubstring("ANOESIS_UPDATE_GOLDEN=1"));
        const auto wav = readWav(o.outputDirectory / "unit-sine.wav");
        REQUIRE(wav.has_value());
        CHECK(sameBits(wav.value_or(WavFile{}).buffer, b));
        CHECK(readText(o.outputDirectory / "unit-sine.sha256") == hashOf(b) + "\n");
        CHECK(fromText(readText(o.outputDirectory / "unit-sine.fingerprint")).has_value());
        CHECK_FALSE(fs::exists(o.goldenDirectory));
    }
}

TEST_CASE("Golden check: a one-ulp change fails the hash where it is checked, and passes the fingerprint",
          "[render][golden-check]")
{
    const auto o = freshOptions("ulp", true);
    const auto c = unitCase();
    const auto b = sine();
    REQUIRE(record(c, b, o).passed);
    auto changed = b;
    changed.channel(1)[5000] = std::nextafter(changed.channel(1)[5000], 2.0f);

    const auto hashed = check(c, changed, o, true);
    INFO(hashed.message);
    CHECK_FALSE(hashed.passed);
    CHECK(hashed.hashCompared);
    CHECK(hashed.fingerprintCompared);
    CHECK(hashed.fingerprintDb < 0.001);
    CHECK_THAT(hashed.message, ContainsSubstring("hash"));
    CHECK(readText(o.outputDirectory / "unit-sine.sha256") == hashOf(changed) + "\n");

    const auto elsewhere = check(c, changed, o, false);
    INFO(elsewhere.message);
    CHECK(elsewhere.passed);
    CHECK(elsewhere.fingerprintCompared);
}

TEST_CASE("Golden check: a 0.1 dB change fails the fingerprint on every platform, and says where",
          "[render][golden-check]")
{
    const auto o = freshOptions("tenth", false);
    const auto c = unitCase();
    const auto b = sine();
    REQUIRE(record(c, b, o).passed);
    const auto changed = withGain(b, 0.1, 2, 1);
    for (const bool checkHash : {true, false})
    {
        CAPTURE(checkHash);
        const auto r = check(c, changed, o, checkHash);
        INFO(r.message);
        CHECK_FALSE(r.passed);
        CHECK(r.fingerprintCompared);
        CHECK_THAT(r.fingerprintDb, WithinAbs(0.1, 0.002));
        CHECK_THAT(r.message, ContainsSubstring("window 2"));
        CHECK_THAT(r.message, ContainsSubstring("channel 1"));
        CHECK_THAT(r.message, ContainsSubstring("600-1200 Hz"));
    }
}

TEST_CASE("Golden check: a 0.01 dB change passes the fingerprint, and fails the hash where it is checked",
          "[render][golden-check]")
{
    const auto o = freshOptions("hundredth", false);
    const auto c = unitCase();
    const auto b = sine();
    REQUIRE(record(c, b, o).passed);
    const auto changed = withGain(b, 0.01, 1, 0);

    const auto elsewhere = check(c, changed, o, false);
    INFO(elsewhere.message);
    CHECK(elsewhere.passed);
    CHECK_THAT(elsewhere.fingerprintDb, WithinAbs(0.01, 0.002));

    const auto hashed = check(c, changed, o, true);
    CHECK_FALSE(hashed.passed);
    CHECK(hashed.hashCompared);
}

TEST_CASE("Golden check: a hash-only case keeps no fingerprint, and is compared only where hashes are",
          "[render][golden-check]")
{
    const auto o = freshOptions("hash-only", true);
    const auto c = unitCase(true);
    const auto b = sine();
    REQUIRE(record(c, b, o).passed);
    CHECK(fs::exists(o.goldenDirectory / "unit-sine.sha256"));
    CHECK_FALSE(fs::exists(o.goldenDirectory / "unit-sine.fingerprint"));

    const auto same = check(c, b, o, true);
    INFO(same.message);
    CHECK(same.passed);
    CHECK(same.hashCompared);
    CHECK_FALSE(same.fingerprintCompared);

    const auto louder = withGain(b, 6.0, 0, 0);
    CHECK_FALSE(check(c, louder, o, true).passed);

    const auto elsewhere = check(c, louder, o, false);
    INFO(elsewhere.message);
    CHECK(elsewhere.passed);
    CHECK_FALSE(elsewhere.hashCompared);
    CHECK_FALSE(elsewhere.fingerprintCompared);
    CHECK_THAT(elsewhere.message, ContainsSubstring("not compared"));
}

TEST_CASE("Golden check: a stale fingerprint fails even when the hash matches", "[render][golden-check]")
{
    const auto o = freshOptions("stale", true);
    const auto c = unitCase();
    const auto b = sine();
    REQUIRE(record(c, b, o).passed);
    auto f = fingerprintOf(b, rate);
    f.levels[17] += 1.0;
    writeText(o.goldenDirectory / "unit-sine.fingerprint", toText(f));
    const auto r = check(c, b, o, true);
    INFO(r.message);
    CHECK_FALSE(r.passed);
    CHECK(r.hashCompared);
    CHECK_THAT(r.fingerprintDb, WithinAbs(1.0, 0.001));
}

TEST_CASE("Golden check: an unreadable fingerprint file fails and is named", "[render][golden-check]")
{
    const auto o = freshOptions("unreadable", false);
    const auto c = unitCase();
    const auto b = sine();
    REQUIRE(record(c, b, o).passed);
    writeText(o.goldenDirectory / "unit-sine.fingerprint", "not a fingerprint\n");
    const auto r = check(c, b, o, false);
    CHECK_FALSE(r.passed);
    CHECK_THAT(r.message, ContainsSubstring("unit-sine.fingerprint"));
}

TEST_CASE("Golden check: a render of another length or rate fails", "[render][golden-check]")
{
    const auto o = freshOptions("length", false);
    const auto c = unitCase();
    const auto b = sine();
    REQUIRE(record(c, b, o).passed);
    Buffer shorter{2, b.numSamples() - Fingerprint::window};
    for (std::size_t ch = 0; ch < 2; ++ch)
    {
        for (std::size_t i = 0; i < shorter.numSamples(); ++i)
        {
            shorter.channel(ch)[i] = b.channel(ch)[i];
        }
    }
    for (const bool checkHash : {true, false})
    {
        CAPTURE(checkHash);
        const auto r = check(c, shorter, o, checkHash);
        INFO(r.message);
        CHECK_FALSE(r.passed);
        CHECK(r.fingerprintCompared);
        CHECK(std::isinf(r.fingerprintDb));

        auto atOtherRate = o;
        atOtherRate.checkHash = checkHash;
        const auto otherRate = checkGoldenRender(c, b, 44100.0, atOtherRate);
        INFO(otherRate.message);
        CHECK_FALSE(otherRate.passed);
        CHECK(std::isinf(otherRate.fingerprintDb));
    }
}

TEST_CASE("Golden renders: every file in tests/golden/render belongs to a reference case", "[render][golden]")
{
    const auto directory = GoldenRenderOptions{}.goldenDirectory;
    REQUIRE(fs::is_directory(directory));
    const auto cases = referenceCases();
    std::set<std::string> expected;
    for (const auto& c : cases)
    {
        expected.insert(c.name + ".sha256");
        if (!c.hashOnly)
        {
            expected.insert(c.name + ".fingerprint");
        }
    }
    std::set<std::string> found;
    for (const auto& entry : fs::directory_iterator{directory})
    {
        found.insert(entry.path().filename().string());
    }
    CHECK(found == expected);
}

// One test per reference case, so CTest names a failure's case and a slow
// build can't time out one long test. Each is registered before the session
// starts, under "Golden render: <case>".

namespace
{

constexpr std::string_view casePrefix = "Golden render: ";

void checkCurrentCase()
{
    const auto testName = Catch::getResultCapture().getCurrentTestName();
    const auto cases = referenceCases();
    const auto* c = findCase(cases, std::string_view{testName}.substr(casePrefix.size()));
    REQUIRE(c != nullptr);
    const auto r = renderCase(*c);
    const auto result = checkGoldenRender(*c, r.audio, r.sampleRate);
    INFO(result.message);
    CHECK(result.passed);
    if (!updateRequestedByEnvironment())
    {
        CHECK(result.hashCompared == hashesCheckedHere());
        CHECK(result.fingerprintCompared == !c->hashOnly);
    }
}

std::size_t registerCaseTests()
{
    // Catch2 keeps the names it is given by reference until the run starts.
    static std::deque<std::string> names;
    for (const auto& c : referenceCases())
    {
        names.push_back(std::string{casePrefix} + c.name);
        REGISTER_TEST_CASE(checkCurrentCase, names.back().c_str(), "[render][golden]");
    }
    return names.size();
}

// NOLINTNEXTLINE(cert-err58-cpp): registration happens before main, as Catch2 requires
const std::size_t caseTestsRegistered = registerCaseTests();

} // namespace

TEST_CASE("Golden renders: every reference case has its own test", "[render][golden]")
{
    CHECK(caseTestsRegistered == referenceCases().size());
}
