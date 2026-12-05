// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// SHA-256 against FIPS 180-4's examples, and a render's hash defined by its
// bytes (M1.8 task 6, stage 1).

#include "sha256.hpp"

#include <anoesis/test/buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using anoesis::test::Buffer;
using anoesis::test::render::hashOf;
using anoesis::test::render::Sha256;

namespace
{

std::string hashText(std::string_view text)
{
    Sha256 h;
    h.update({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}); // NOLINT
    return h.hex();
}

} // namespace

TEST_CASE("SHA-256 gives FIPS 180-4's digests", "[render][sha256]")
{
    CHECK(hashText("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(hashText("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hashText("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const std::string million(1'000'000, 'a');
    CHECK(hashText(million) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("SHA-256 is the same however the bytes are split", "[render][sha256]")
{
    std::vector<std::uint8_t> bytes(1000);
    for (std::size_t i = 0; i < bytes.size(); ++i)
    {
        bytes[i] = static_cast<std::uint8_t>((i * 7U) + 3U);
    }
    Sha256 whole;
    whole.update(bytes);
    const auto expected = whole.hex();
    REQUIRE(expected.size() == 64);
    for (const std::size_t piece : {std::size_t{1}, std::size_t{55}, std::size_t{63}, std::size_t{64}, std::size_t{65}})
    {
        CAPTURE(piece);
        Sha256 split;
        for (std::size_t at = 0; at < bytes.size(); at += piece)
        {
            split.update(std::span{bytes}.subspan(at, std::min(piece, bytes.size() - at)));
        }
        CHECK(split.hex() == expected);
    }
}

TEST_CASE("A render's hash is its frames' little-endian float bytes", "[render][sha256]")
{
    Buffer audio{2, 2};
    audio.channel(0)[0] = 1.0f;  // 00 00 80 3f
    audio.channel(1)[0] = -2.0f; // 00 00 00 c0
    audio.channel(0)[1] = 0.5f;  // 00 00 00 3f
    audio.channel(1)[1] = -0.0f; // 00 00 00 80
    constexpr std::array<std::uint8_t, 16> bytes{
        0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x00, 0xc0, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x80,
    };
    Sha256 h;
    h.update(bytes);
    CHECK(hashOf(audio) == h.hex());
}
