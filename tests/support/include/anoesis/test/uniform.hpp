// Test support: uniform draws that are the same on every standard library.
//
// The standard fixes each engine's sequence (std::mt19937, std::mt19937_64)
// but not what std::uniform_real_distribution or uniform_int_distribution
// makes of it: libc++, libstdc++ and Microsoft's library turn one seed into
// different values. Version CI's Linux run found a random test patch that
// sounded on macOS and was nearly silent there (M1.12 task 3). These map the
// engine's words the same way everywhere, as drop-in replacements.

#pragma once

#include <concepts>
#include <cstdint>
#include <limits>
#include <random>
#include <type_traits>

namespace anoesis::test
{

/// 64 bits from one draw of a 64-bit engine, or two of a 32-bit one (the
/// first the high half).
template <std::uniform_random_bit_generator Engine>
[[nodiscard]] std::uint64_t bits64(Engine& engine)
{
    constexpr auto span = static_cast<std::uint64_t>(Engine::max() - Engine::min());
    if constexpr (span == std::numeric_limits<std::uint64_t>::max())
    {
        return static_cast<std::uint64_t>(engine() - Engine::min());
    }
    else
    {
        static_assert(span == std::numeric_limits<std::uint32_t>::max(), "a 32-bit or 64-bit engine");
        const auto high = static_cast<std::uint64_t>(engine() - Engine::min());
        const auto low = static_cast<std::uint64_t>(engine() - Engine::min());
        return (high << 32U) | low;
    }
}

/// Reals in [a, b): the top 24 bits (float) or 53 (double) of 64 as a
/// fraction, scaled.
template <std::floating_point T>
struct UniformReal
{
    T a = 0;
    T b = 1;

    template <std::uniform_random_bit_generator Engine>
    [[nodiscard]] T operator()(Engine& engine) const
    {
        constexpr int digits = std::numeric_limits<T>::digits;
        const auto word = bits64(engine) >> static_cast<unsigned>(64 - digits);
        const T fraction = static_cast<T>(word) / static_cast<T>(std::uint64_t{1} << static_cast<unsigned>(digits));
        // Two statements, so the product is rounded before a is added: within
        // one expression Apple Clang may fuse them (one rounding, arm64's
        // fmadd) where GCC and MSVC on x86-64 round twice, and the last bit of
        // a draw would then depend on the platform.
        const T scaled = (b - a) * fraction;
        return a + scaled;
    }
};

/// Integers in [a, b]: a plus 64 bits modulo the count. The bias is below
/// 2^-40 for any count a test uses.
template <std::integral T>
struct UniformInt
{
    T a = 0;
    T b = std::numeric_limits<T>::max();

    template <std::uniform_random_bit_generator Engine>
    [[nodiscard]] T operator()(Engine& engine) const
    {
        using Wide = std::conditional_t<std::is_signed_v<T>, std::int64_t, std::uint64_t>;
        const auto count = static_cast<std::uint64_t>(static_cast<Wide>(b) - static_cast<Wide>(a)) + 1U;
        const auto offset = count == 0 ? bits64(engine) : bits64(engine) % count;
        return static_cast<T>(static_cast<Wide>(a) + static_cast<Wide>(offset));
    }
};

} // namespace anoesis::test
