// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// SHA-256 (FIPS 180-4), for golden renders kept as a hash of their samples
// (M1.8 task 6, stage 1; docs/dsp/golden-renders.md). Hand-written: no
// dependency, and the same on every platform.

#pragma once

#include <anoesis/test/buffer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace anoesis::test::render
{

class Sha256
{
public:
    Sha256() noexcept;
    void update(std::span<const std::uint8_t> bytes) noexcept;
    /// The digest as 64 lower-case hex digits. Call once.
    [[nodiscard]] std::string hex();

private:
    void compress(const std::uint8_t* chunk) noexcept;

    std::array<std::uint32_t, 8> state{};
    std::array<std::uint8_t, 64> pending{};
    std::size_t pendingCount = 0;
    std::uint64_t totalBytes = 0;
};

/// The hash of a render: its frames in order, each channel's sample as four
/// little-endian bytes of its IEEE-754 bits (a float WAV's data chunk).
[[nodiscard]] std::string hashOf(const Buffer& audio);

} // namespace anoesis::test::render
