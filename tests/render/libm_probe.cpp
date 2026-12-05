// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Stage 1's libm probe (M1.8 task 6; docs/dsp/golden-renders.md): built into
// anoesis_render only with ANOESIS_RENDER_LIBM_PROBE (macOS), never into a
// build that is checked. It replaces the math functions the library calls, so
// a render shows how far a different libm moves it. The executable's own
// definitions win over libSystem's for every object linked into it, the
// library's included.
//
//   ANOESIS_LIBM_PROBE=round  the float functions computed in double and
//                             rounded once (a correctly rounded libm, as
//                             recent glibc's are); the double ones unchanged
//   ANOESIS_LIBM_PROBE=nudge  every result moved by one ulp for half the
//                             arguments, chosen by a hash (a worst case)
//
// At exit it prints how many calls each function took, to stderr, so a
// function the compiler inlined or folded shows as 0.

// NOLINTBEGIN: this file deliberately defines C library functions.
#include <dlfcn.h>
#include <math.h>

#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{

enum class Mode
{
    off,
    round,
    nudge,
};

Mode mode()
{
    static const Mode m = []
    {
        const char* v = std::getenv("ANOESIS_LIBM_PROBE");
        if (v != nullptr && std::strcmp(v, "round") == 0)
        {
            return Mode::round;
        }
        if (v != nullptr && std::strcmp(v, "nudge") == 0)
        {
            return Mode::nudge;
        }
        return Mode::off;
    }();
    return m;
}

constexpr std::array<const char*, 20> names{"sinf",   "cosf", "tanf",    "expf",  "exp2f", "logf",  "log2f",
                                            "log10f", "powf", "sincosf", "sin",   "cos",   "tan",   "exp",
                                            "exp2",   "log",  "log2",    "log10", "pow",   "sincos"};
std::array<std::atomic<std::uint64_t>, names.size()> calls{};

struct Report
{
    ~Report()
    {
        std::fprintf(stderr, "libm probe (%s):",
                     mode() == Mode::round   ? "round"
                     : mode() == Mode::nudge ? "nudge"
                                             : "off");
        for (std::size_t i = 0; i < names.size(); ++i)
        {
            std::fprintf(stderr, " %s %llu", names[i], static_cast<unsigned long long>(calls[i].load()));
        }
        std::fprintf(stderr, "\n");
    }
} report;

template <typename F>
F real(const char* name)
{
    return reinterpret_cast<F>(dlsym(RTLD_NEXT, name));
}

bool chosen(std::uint64_t bits)
{
    bits ^= bits >> 33U;
    bits *= 0xff51afd7ed558ccdULL;
    bits ^= bits >> 33U;
    return (bits & 1U) != 0;
}

float nudged(float x, float y)
{
    if (mode() != Mode::nudge || !chosen(std::bit_cast<std::uint32_t>(x)) || !isfinite(y))
    {
        return y;
    }
    return nextafterf(y, (std::bit_cast<std::uint32_t>(x) & 2U) != 0 ? INFINITY : -INFINITY);
}

double nudged(double x, double y)
{
    if (mode() != Mode::nudge || !chosen(std::bit_cast<std::uint64_t>(x)) || !isfinite(y))
    {
        return y;
    }
    return nextafter(y, (std::bit_cast<std::uint64_t>(x) & 2U) != 0 ? INFINITY : -INFINITY);
}

using F1 = float (*)(float);
using F2 = float (*)(float, float);
using D1 = double (*)(double);
using D2 = double (*)(double, double);

float probe1(std::size_t id, float x, const char* fname, const char* dname)
{
    ++calls[id];
    static_cast<void>(dname);
    if (mode() == Mode::round)
    {
        static_cast<void>(fname);
        return static_cast<float>(real<D1>(dname)(static_cast<double>(x)));
    }
    return nudged(x, real<F1>(fname)(x));
}

double probeD1(std::size_t id, double x, const char* dname)
{
    ++calls[id];
    return nudged(x, real<D1>(dname)(x));
}

} // namespace

extern "C"
{
    float sinf(float x)
    {
        return probe1(0, x, "sinf", "sin");
    }
    float cosf(float x)
    {
        return probe1(1, x, "cosf", "cos");
    }
    float tanf(float x)
    {
        return probe1(2, x, "tanf", "tan");
    }
    float expf(float x)
    {
        return probe1(3, x, "expf", "exp");
    }
    float exp2f(float x)
    {
        return probe1(4, x, "exp2f", "exp2");
    }
    float logf(float x)
    {
        return probe1(5, x, "logf", "log");
    }
    float log2f(float x)
    {
        return probe1(6, x, "log2f", "log2");
    }
    float log10f(float x)
    {
        return probe1(7, x, "log10f", "log10");
    }
    float powf(float x, float y)
    {
        ++calls[8];
        if (mode() == Mode::round)
        {
            return static_cast<float>(real<D2>("pow")(static_cast<double>(x), static_cast<double>(y)));
        }
        return nudged(x + y, real<F2>("powf")(x, y));
    }
    // Apple's compiler joins sinf and cosf of one argument into this.
    __float2 __sincosf_stret(float x)
    {
        ++calls[9];
        return {sinf(x), cosf(x)};
    }
    double sin(double x)
    {
        return probeD1(10, x, "sin");
    }
    double cos(double x)
    {
        return probeD1(11, x, "cos");
    }
    double tan(double x)
    {
        return probeD1(12, x, "tan");
    }
    double exp(double x)
    {
        return probeD1(13, x, "exp");
    }
    double exp2(double x)
    {
        return probeD1(14, x, "exp2");
    }
    double log(double x)
    {
        return probeD1(15, x, "log");
    }
    double log2(double x)
    {
        return probeD1(16, x, "log2");
    }
    double log10(double x)
    {
        return probeD1(17, x, "log10");
    }
    double pow(double x, double y)
    {
        ++calls[18];
        return nudged(x + y, real<D2>("pow")(x, y));
    }
    __double2 __sincos_stret(double x)
    {
        ++calls[19];
        return {sin(x), cos(x)};
    }
}
// NOLINTEND
