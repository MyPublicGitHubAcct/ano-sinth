// Tests for the portable uniform draws: the same values from the same seed on
// every standard library, unlike std's distributions.

#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

using namespace anoesis::test;
using Catch::Matchers::WithinULP;

namespace
{

/// An engine that hands out the words it was given, in order.
struct Scripted
{
    using result_type = std::uint64_t;
    static constexpr result_type min()
    {
        return 0;
    }
    static constexpr result_type max()
    {
        return ~result_type{0};
    }
    std::vector<result_type> words;
    std::size_t next = 0;
    result_type operator()()
    {
        return words.at(next++);
    }
};

/// The same for a 32-bit engine.
struct Scripted32
{
    using result_type = std::uint32_t;
    static constexpr result_type min()
    {
        return 0;
    }
    static constexpr result_type max()
    {
        return ~result_type{0};
    }
    std::vector<result_type> words;
    std::size_t next = 0;
    result_type operator()()
    {
        return words.at(next++);
    }
};

constexpr std::uint64_t top = ~std::uint64_t{0};

} // namespace

TEST_CASE("Uniform draws: 64 bits from either engine, as the standard defines its sequence", "[support][uniform]")
{
    // The standard's own check values: the 10000th output of each engine
    // default-constructed ([rand.predef]).
    std::mt19937_64 e64; // NOLINT(bugprone-random-generator-seed): the standard's check value needs the default seed
    e64.discard(9999);
    CHECK(bits64(e64) == 9981545732273789042ULL);
    std::mt19937 e32; // NOLINT(bugprone-random-generator-seed): the standard's check value needs the default seed
    e32.discard(9999);
    Scripted32 pair{.words = {0x89abcdefU, 0x01234567U}};
    CHECK(bits64(pair) == 0x89abcdef01234567ULL); // the first draw is the high half
    CHECK(static_cast<std::uint32_t>(e32()) == 4123659995U);
}

TEST_CASE("Uniform draws: reals in [a, b) from the top bits, the ends where they belong", "[support][uniform]")
{
    Scripted e{.words = {0, top, std::uint64_t{1} << 63U, 0, top, std::uint64_t{1} << 63U}};
    const UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    CHECK_THAT(unit(e), WithinULP(0.0f, 0));
    CHECK_THAT(unit(e), WithinULP(1.0f - 0x1p-24f, 0)); // below 1
    CHECK_THAT(unit(e), WithinULP(0.5f, 0));
    const UniformReal<double> wide{.a = -1.0, .b = 3.0};
    CHECK_THAT(wide(e), WithinULP(-1.0, 0));
    CHECK(wide(e) < 3.0);
    CHECK_THAT(wide(e), WithinULP(1.0, 0));

    // The product is rounded before a is added, on every compiler: Apple
    // Clang would otherwise fuse them into one rounding (arm64's fmadd) and
    // GCC and MSVC on x86-64 would not. This word is one where the two differ.
    Scripted f{.words = {0x1aaad0000000000ULL}};
    const UniformReal<float> wider{.a = -0.1f, .b = 1.1f};
    CHECK_THAT(wider(f), WithinULP(-0x1.79996cp-4f, 0)); // fused: -0x1.79996ep-4f
}

TEST_CASE("Uniform draws: integers in [a, b], every value reached, signed or not", "[support][uniform]")
{
    Scripted e{.words = {0, 1, 2, 3, 4, top}};
    const UniformInt<std::size_t> index{.a = 10, .b = 14};
    std::vector<std::size_t> got;
    got.reserve(5);
    for (int i = 0; i < 5; ++i)
    {
        got.push_back(index(e));
    }
    CHECK(got == std::vector<std::size_t>{10, 11, 12, 13, 14});
    CHECK(index(e) == 10 + (top % 5));

    Scripted s{.words = {0, 7, 255}};
    const UniformInt<int> byte{.a = -128, .b = 127};
    CHECK(byte(s) == -128);
    CHECK(byte(s) == -121);
    CHECK(byte(s) == 127);
}

TEST_CASE("Uniform draws: one seed, one sequence, whatever the library", "[support][uniform]")
{
    // Each value is the engine's next word mapped as above, and the standard
    // fixes the words: so the values are the same everywhere.
    std::mt19937_64 e{5}; // NOLINT(bugprone-random-generator-seed): one seed, compared below
    const UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    const UniformInt<std::size_t> pick{.a = 0, .b = 99};
    const float first = unit(e);
    const std::size_t second = pick(e);
    std::mt19937_64 again{5}; // NOLINT(bugprone-random-generator-seed): the same seed again
    CHECK(bits64(again) >> 40U == static_cast<std::uint64_t>(first * 0x1p24f));
    CHECK(bits64(again) % 100 == second);
}
