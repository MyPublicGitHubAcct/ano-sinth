// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "sha256.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace anoesis::test::render
{

namespace
{

constexpr std::array<std::uint32_t, 64> roundConstants{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

constexpr std::size_t blockBytes = 64;

} // namespace

Sha256::Sha256() noexcept
    : state{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU, 0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U}
{
}

void Sha256::compress(const std::uint8_t* chunk) noexcept
{
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16; ++i)
    {
        // NOLINTBEGIN(cppcoreguidelines-pro-bounds-pointer-arithmetic): a 64-byte block
        w[i] = (static_cast<std::uint32_t>(chunk[4 * i]) << 24U) |
               (static_cast<std::uint32_t>(chunk[(4 * i) + 1]) << 16U) |
               (static_cast<std::uint32_t>(chunk[(4 * i) + 2]) << 8U) | static_cast<std::uint32_t>(chunk[(4 * i) + 3]);
        // NOLINTEND(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
    for (std::size_t i = 16; i < 64; ++i)
    {
        const auto s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3U);
        const auto s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10U);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    auto v = state;
    for (std::size_t i = 0; i < 64; ++i)
    {
        const auto s1 = std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25);
        const auto choose = (v[4] & v[5]) ^ (~v[4] & v[6]);
        const auto t1 = v[7] + s1 + choose + roundConstants[i] + w[i];
        const auto s0 = std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22);
        const auto majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        const auto t2 = s0 + majority;
        v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
    }
    for (std::size_t i = 0; i < state.size(); ++i)
    {
        state[i] += v[i];
    }
}

void Sha256::update(std::span<const std::uint8_t> bytes) noexcept
{
    totalBytes += bytes.size();
    for (const auto b : bytes)
    {
        pending[pendingCount++] = b;
        if (pendingCount == blockBytes)
        {
            compress(pending.data());
            pendingCount = 0;
        }
    }
}

std::string Sha256::hex()
{
    const std::uint64_t bits = totalBytes * 8U;
    constexpr std::array<std::uint8_t, 1> one{0x80};
    update(one);
    constexpr std::array<std::uint8_t, 1> zero{0x00};
    while (pendingCount != blockBytes - 8)
    {
        update(zero);
    }
    std::array<std::uint8_t, 8> length{};
    for (std::size_t i = 0; i < 8; ++i)
    {
        length[i] = static_cast<std::uint8_t>(bits >> (56U - (8U * i)));
    }
    update(length);
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (const auto word : state)
    {
        for (int shift = 28; shift >= 0; shift -= 4)
        {
            out.push_back(digits[(word >> static_cast<unsigned>(shift)) & 0xFU]);
        }
    }
    return out;
}

std::string hashOf(const Buffer& audio)
{
    Sha256 h;
    std::array<std::uint8_t, 4> bytes{};
    for (std::size_t i = 0; i < audio.numSamples(); ++i)
    {
        for (std::size_t c = 0; c < audio.numChannels(); ++c)
        {
            const auto bits = std::bit_cast<std::uint32_t>(audio.channel(c)[i]);
            for (std::size_t k = 0; k < 4; ++k)
            {
                bytes[k] = static_cast<std::uint8_t>(bits >> (8U * k));
            }
            h.update(bytes);
        }
    }
    return h.hex();
}

} // namespace anoesis::test::render
