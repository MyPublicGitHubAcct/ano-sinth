// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#pragma once

#include <compare>
#include <cstdint>

#if defined(_MSC_VER) && defined(_M_X64) && !defined(__clang__)
#include <intrin.h>
#endif

/// 128-bit unsigned arithmetic for exact positions (the arpeggiator's clock,
/// docs/dsp/arpeggiator-clock.md): a 64 x 64-bit product, a sum and a
/// difference, and the division of a 128-bit value by a 64-bit one whose
/// quotient fits 64 bits.
///
/// The division uses the compiler's 128-bit integer where it has one (Clang,
/// GCC), MSVC's _udiv128 on x64, and otherwise a portable shift-and-subtract
/// loop (divModPortable, also exposed so tests can check the paths agree).
/// constexpr where the language allows, noexcept, no allocation.
/// Doc: docs/dsp/arpeggiator-clock.md
namespace anoesis::dsp
{

/// An unsigned 128-bit value; compares as one number.
struct UInt128
{
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;

    friend constexpr auto operator<=>(const UInt128&, const UInt128&) noexcept = default;
};

/// a x b, exactly.
[[nodiscard]] constexpr UInt128 mulWide(std::uint64_t a, std::uint64_t b) noexcept
{
    constexpr std::uint64_t mask = 0xFFFFFFFFU;
    const std::uint64_t aLo = a & mask;
    const std::uint64_t aHi = a >> 32U;
    const std::uint64_t bLo = b & mask;
    const std::uint64_t bHi = b >> 32U;
    const std::uint64_t ll = aLo * bLo;
    const std::uint64_t lh = aLo * bHi;
    const std::uint64_t hl = aHi * bLo;
    const std::uint64_t hh = aHi * bHi;
    const std::uint64_t mid = (ll >> 32U) + (lh & mask) + (hl & mask);
    return {.hi = hh + (lh >> 32U) + (hl >> 32U) + (mid >> 32U), .lo = (mid << 32U) | (ll & mask)};
}

/// a + b, modulo 2^128.
[[nodiscard]] constexpr UInt128 addWide(UInt128 a, UInt128 b) noexcept
{
    const std::uint64_t lo = a.lo + b.lo;
    return {.hi = a.hi + b.hi + (lo < a.lo ? 1U : 0U), .lo = lo};
}

/// a - b, modulo 2^128.
[[nodiscard]] constexpr UInt128 subWide(UInt128 a, UInt128 b) noexcept
{
    return {.hi = a.hi - b.hi - (a.lo < b.lo ? 1U : 0U), .lo = a.lo - b.lo};
}

struct WideDivision
{
    std::uint64_t quotient = 0;
    std::uint64_t remainder = 0;
};

/// x / d for x.hi < d (so the quotient fits 64 bits), by shift and subtract.
[[nodiscard]] constexpr WideDivision divModPortable(UInt128 x, std::uint64_t d) noexcept
{
    std::uint64_t rem = x.hi;
    std::uint64_t q = 0;
    for (int i = 63; i >= 0; --i)
    {
        const bool carry = (rem >> 63U) != 0;
        rem = (rem << 1U) | ((x.lo >> static_cast<unsigned>(i)) & 1U);
        q <<= 1U;
        if (carry || rem >= d)
        {
            rem -= d;
            q |= 1U;
        }
    }
    return {.quotient = q, .remainder = rem};
}

/// x / d for x.hi < d: the fastest exact path the compiler has.
[[nodiscard]] inline WideDivision divModWide(UInt128 x, std::uint64_t d) noexcept
{
#ifdef __SIZEOF_INT128__
    __extension__ using Wide = unsigned __int128;
    const Wide n = (static_cast<Wide>(x.hi) << 64U) | x.lo;
    return {.quotient = static_cast<std::uint64_t>(n / d), .remainder = static_cast<std::uint64_t>(n % d)};
#elif defined(_MSC_VER) && defined(_M_X64) && !defined(__clang__)
    std::uint64_t remainder = 0;
    const std::uint64_t quotient = _udiv128(x.hi, x.lo, d, &remainder);
    return {.quotient = quotient, .remainder = remainder};
#else
    return divModPortable(x, d);
#endif
}

/// ceil(x / d), for x.hi < d.
[[nodiscard]] inline std::uint64_t divCeilWide(UInt128 x, std::uint64_t d) noexcept
{
    const auto r = divModWide(x, d);
    return r.quotient + (r.remainder != 0 ? 1U : 0U);
}

} // namespace anoesis::dsp
