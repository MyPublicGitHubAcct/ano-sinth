// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's distortion (M1.7 task 1, stage 2;
// docs/dsp/distortion.md#as-built): the type registry, the shapes and laws,
// and dsp::effects::Distortion bit for bit the stage-1 prototype in its
// decided settings (distortion_candidates.hpp, Settings{}) at host blocks
// 1, 37 and 4096, with the deliberate breaks each told apart; off, silence,
// at rest, the knobs' clamps, allocation and the lifecycle contract.

#include "distortion_candidates.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/core/processor.hpp>
#include <anoesis/dsp/effects/distortion.hpp>
#include <anoesis/dsp/effects/waveshapers.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/signals.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <vector>

namespace fx = anoesis::dsp::effects;
namespace proto = anoesis::test::distortion;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinULP;

namespace
{

constexpr float rate = 48000.0f;

/// A stereo test signal: a sweep of levels, so every type's curve and the
/// crushers' steps are crossed; different on each channel.
Buffer probe(std::size_t n)
{
    Buffer b{2, n};
    const auto left = anoesis::test::sine(330.0, rate, n, 0.9);
    const auto right = anoesis::test::sine(517.0, rate, n, 0.6);
    for (std::size_t i = 0; i < n; ++i)
    {
        const float swell = 0.3f + (0.7f * static_cast<float>(i) / static_cast<float>(n));
        b.channel(0)[i] = left[i] * swell;
        b.channel(1)[i] = right[i] * (1.3f - swell);
    }
    return b;
}

/// A script of events at host samples, applied to either processor, so the
/// two see the same changes at the same samples.
struct Event
{
    std::size_t at = 0;
    enum class What : std::uint8_t
    {
        amount,
        dryWet,
        enabled,
    } what = What::amount;
    float value = 0.0f;
};

const std::vector<Event>& script()
{
    using enum Event::What;
    static const std::vector<Event> events{
        {.at = 700, .what = amount, .value = 7.5f},   {.at = 1500, .what = dryWet, .value = 0.4f},
        {.at = 2600, .what = enabled, .value = 0.0f}, {.at = 3100, .what = amount, .value = 1.0f},
        {.at = 3900, .what = enabled, .value = 1.0f}, {.at = 4400, .what = amount, .value = 12.0f},
        {.at = 5300, .what = dryWet, .value = 1.0f},  {.at = 6100, .what = amount, .value = -3.0f},
        {.at = 7000, .what = amount, .value = 4.2f},
    };
    return events;
}

template <typename D>
void apply(D& d, const Event& e)
{
    switch (e.what)
    {
    case Event::What::amount:
        d.setAmount(e.value);
        break;
    case Event::What::dryWet:
        d.setDryWet(e.value);
        break;
    case Event::What::enabled:
        d.setEnabled(e.value > 0.5f);
        break;
    }
}

/// Renders `input` in host blocks of `block` samples, split at each event.
template <typename D>
Buffer render(D& d, const Buffer& input, std::size_t block, const std::vector<Event>& events)
{
    Buffer out = input;
    const auto all = out.block();
    const auto n = out.numSamples();
    std::size_t next = 0;
    std::size_t at = 0;
    while (at < n)
    {
        while (next < events.size() && events[next].at == at)
        {
            apply(d, events[next]);
            ++next;
        }
        auto end = std::min(n, at + block);
        if (next < events.size() && events[next].at < end)
        {
            end = events[next].at;
        }
        d.process(all.subBlock(at, end - at));
        at = end;
    }
    return out;
}

fx::Distortion library(fx::DistortionType type, float amount, float dryWet, std::size_t maxBlock = 4096)
{
    fx::Distortion d;
    d.setType(type);
    d.prepare({.sampleRate = rate, .maxBlockSize = maxBlock, .numChannels = 2});
    d.setAmountImmediately(amount);
    d.setDryWetImmediately(dryWet);
    return d;
}

proto::Distortion prototype(proto::Type type, const proto::Settings& settings, float amount, float dryWet)
{
    proto::Distortion d{settings};
    d.setType(type);
    d.prepare({.sampleRate = rate, .maxBlockSize = 4096, .numChannels = 2});
    d.setAmountImmediately(amount);
    d.setDryWetImmediately(dryWet);
    return d;
}

/// Every type, in the registry's order.
constexpr auto libraryTypes = []
{
    std::array<fx::DistortionType, fx::distortionTypeCount> types{};
    for (std::size_t i = 0; i < types.size(); ++i)
    {
        types[i] = fx::distortionTypeEntries[i].id;
    }
    return types;
}();

proto::Type prototypeType(fx::DistortionType t)
{
    return proto::allTypes[static_cast<std::size_t>(t)];
}

} // namespace

TEST_CASE("Distortion: the type registry", "[distortion]")
{
    STATIC_REQUIRE(fx::distortionTypeCount == 5);
    constexpr std::array<std::string_view, 5> keys{"overdrive", "foldback", "clip", "decimate", "bitcrush"};
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        const auto& row = fx::distortionTypeRow(static_cast<fx::DistortionType>(i));
        CHECK(std::string_view{row.key} == keys[i]);
    }
    CHECK(fx::distortionTypeRow(fx::DistortionType::overdrive).kind == fx::DistortionKind::shaper);
    CHECK(fx::distortionTypeRow(fx::DistortionType::foldback).kind == fx::DistortionKind::shaper);
    CHECK(fx::distortionTypeRow(fx::DistortionType::clip).kind == fx::DistortionKind::shaper);
    CHECK(fx::distortionTypeRow(fx::DistortionType::decimate).kind == fx::DistortionKind::sampleAndHold);
    CHECK(fx::distortionTypeRow(fx::DistortionType::bitcrush).kind == fx::DistortionKind::quantiser);
    // Out of range: Overdrive's row.
    CHECK(std::string_view{fx::distortionTypeRow(static_cast<fx::DistortionType>(9)).key} == "overdrive");
}

TEST_CASE("Distortion: the shapes and laws are the prototype's to the bit", "[distortion]")
{
    for (int k = -4000; k <= 4000; ++k)
    {
        const float v = (0.01f * static_cast<float>(k)) + 0.0037f;
        REQUIRE_THAT(fx::overdrive(v), WithinULP(proto::shapeOverdrive(proto::OverdriveShape::tanh, v), 0));
        REQUIRE_THAT(fx::foldback(v), WithinULP(proto::shapeFold(proto::FoldShape::triangle, v), 0));
        REQUIRE_THAT(fx::hardClip(v), WithinULP(proto::shapeClip(v), 0));
        REQUIRE_THAT(fx::quantise(v * 0.025f, 37.3f),
                     WithinULP(proto::quantise(proto::Quantiser::midTread, v * 0.025f, 37.3f), 0));
    }
    for (int k = 0; k <= 1000; ++k)
    {
        const float a = 0.01f * static_cast<float>(k);
        REQUIRE_THAT(fx::distortionDrive(a), WithinULP(proto::driveGain(proto::DriveLaw::decibels, a), 0));
        REQUIRE_THAT(fx::bitcrushLevels(a),
                     WithinULP(anoesis::dsp::fastExp2(proto::crushBits(proto::BitsLaw::continuous, a) - 1.0f), 0));
        REQUIRE_THAT(fx::decimateHoldSeconds(a), WithinULP(proto::holdSeconds(a), 0));
    }
    CHECK_THAT(fx::distortionDrive(0.0f), WithinULP(1.0f, 0));
    CHECK_THAT(fx::bitcrushLevels(0.0f), WithinULP(32768.0f, 0));
    CHECK_THAT(fx::bitcrushLevels(10.0f), WithinULP(1.0f, 0));
    CHECK_THAT(fx::decimateHoldSeconds(0.0f), WithinULP(0.0f, 0));
}

TEST_CASE("Distortion: bit for bit the prototype's decided settings at any host block", "[distortion]")
{
    const auto input = probe(8192);
    const proto::Settings decided;
    for (const auto type : libraryTypes)
    {
        for (const float amount : {0.0f, 3.0f, 10.0f})
        {
            auto reference = prototype(prototypeType(type), decided, amount, 0.85f);
            const auto expected = render(reference, input, 4096, script());
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                auto d = library(type, amount, 0.85f);
                INFO("type " << fx::distortionTypeRow(type).key << ", Amount " << amount << ", block " << block);
                CHECK(bitIdentical(render(d, input, block, script()), expected));
            }
        }
    }
}

TEST_CASE("Distortion: the deliberate breaks are each told apart", "[distortion]")
{
    // The bit-for-bit test above would catch each undecided setting: the
    // library differs from the prototype under every one.
    const auto input = probe(8192);
    struct Break
    {
        const char* name = "";
        fx::DistortionType type = fx::DistortionType::overdrive;
        proto::Settings settings;
    };
    using enum fx::DistortionType;
    using anoesis::dsp::OversamplingFactor;
    std::vector<Break> breaks;
    const auto add = [&breaks](const char* name, fx::DistortionType type, const proto::Settings& settings)
    {
        breaks.push_back({.name = name, .type = type, .settings = settings});
    };
    add("the cubic", overdrive, {.overdrive = proto::OverdriveShape::cubic});
    add("the sine fold", foldback, {.fold = proto::FoldShape::sine});
    add("a gain-linear drive", clip, {.driveLaw = proto::DriveLaw::linear});
    add("a make-up", clip, {.makeUp = proto::MakeUp::inverse});
    add("truncation", bitcrush, {.quantiser = proto::Quantiser::floor});
    add("whole bits", bitcrush, {.bitsLaw = proto::BitsLaw::integer});
    add("Bitcrush at the host rate", bitcrush, {.crushRate = proto::CrushRate::host});
    add("a hold in samples", decimate, {.holdClock = proto::HoldClock::hostSamples});
    add("2x", overdrive, {.factor = OversamplingFactor::two});
    add("the mix at the host rate", overdrive, {.mixPlace = proto::MixPlace::hostDelayed});
    add("equal power", overdrive, {.mixLaw = proto::MixLaw::equalPower});
    add("skipped ramps", overdrive, {.rampSeconds = 0.0f});
    add("a skip switch", overdrive, {.switching = proto::Switching::skip});
    REQUIRE(breaks.size() == 13);
    for (const auto& b : breaks)
    {
        auto reference = prototype(prototypeType(b.type), b.settings, 3.0f, 0.85f);
        auto d = library(b.type, 3.0f, 0.85f);
        INFO(b.name);
        CHECK_FALSE(bitIdentical(render(d, input, 512, script()), render(reference, input, 512, script())));
    }
}

TEST_CASE("Distortion: a knob moved during the switch-off's fade doesn't make the output depend on the blocks",
          "[distortion]")
{
    // Found by the chorus's stage 2 (2026-11-29): the ramps ran on to the end
    // of the host's block in which the fade ended, and then stood still
    // while off, so after switching on again the ramp resumed from a point
    // that depended on the blocks. Fixed in the library and the prototype.
    const auto input = probe(8192);
    const std::vector<Event> events{
        {.at = 1000, .what = Event::What::enabled, .value = 0.0f},
        {.at = 1200, .what = Event::What::amount, .value = 8.0f},
        {.at = 1300, .what = Event::What::dryWet, .value = 1.0f},
        {.at = 3000, .what = Event::What::enabled, .value = 1.0f},
    };
    const proto::Settings decided;
    auto reference = prototype(proto::Type::overdrive, decided, 3.0f, 0.5f);
    const auto expected = render(reference, input, 4096, events);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
    {
        auto d = library(fx::DistortionType::overdrive, 3.0f, 0.5f);
        INFO("block " << block);
        CHECK(bitIdentical(render(d, input, block, events), expected));
    }
}

TEST_CASE("Distortion: off is the input to the bit, and costs no state", "[distortion]")
{
    const auto input = probe(4096);
    for (const auto type : libraryTypes)
    {
        auto d = library(type, 6.0f, 1.0f);
        d.setEnabledImmediately(false);
        CHECK_FALSE(d.enabled());
        CHECK(d.isAtRest());
        CHECK(bitIdentical(render(d, input, 512, {}), input));
    }
}

TEST_CASE("Distortion: silence gives silence, and the effect comes to rest", "[distortion]")
{
    for (const auto type : libraryTypes)
    {
        auto d = library(type, 6.0f, 1.0f, 512);
        auto loud = probe(4800);
        render(d, loud, 512, {});
        CHECK_FALSE(d.isAtRest());
        Buffer silence{2, 48000};
        const auto out = render(d, silence, 512, {});
        // The halfbands flush once a block: exact zero within 32 ms (table 10).
        const auto quiet = static_cast<std::size_t>(0.04f * rate);
        for (std::size_t c = 0; c < 2; ++c)
        {
            for (std::size_t i = quiet; i < out.numSamples(); ++i)
            {
                REQUIRE_THAT(out.channel(c)[i], WithinULP(0.0f, 0));
            }
        }
        INFO("type " << fx::distortionTypeRow(type).key);
        CHECK(d.isAtRest());
    }
}

TEST_CASE("Distortion: the knobs clamp to their ranges, and the latency is the oversampler's", "[distortion]")
{
    const auto input = probe(4096);
    auto over = library(fx::DistortionType::clip, 25.0f, 3.0f);
    auto top = library(fx::DistortionType::clip, 10.0f, 1.0f);
    CHECK(bitIdentical(render(over, input, 512, {}), render(top, input, 512, {})));

    auto under = library(fx::DistortionType::clip, -5.0f, -1.0f);
    auto bottom = library(fx::DistortionType::clip, 0.0f, 0.0f);
    CHECK(bitIdentical(render(under, input, 512, {}), render(bottom, input, 512, {})));

    CHECK_THAT(top.latencySamples(), WithinAbs(4.3035, 0.01));
}

TEST_CASE("Distortion: a mono input stays mono", "[distortion]")
{
    Buffer mono{2, 4096};
    const auto x = anoesis::test::sine(220.0, rate, 4096, 0.8);
    std::ranges::copy(x, mono.channel(0).begin());
    std::ranges::copy(x, mono.channel(1).begin());
    for (const auto type : libraryTypes)
    {
        auto d = library(type, 5.0f, 0.7f);
        const auto out = render(d, mono, 512, {});
        CHECK(std::ranges::equal(out.channel(0), out.channel(1)));
    }
}

TEST_CASE("Distortion: process doesn't allocate", "[distortion]")
{
    for (const auto type : libraryTypes)
    {
        auto d = library(type, 4.0f, 0.5f, 512);
        Buffer buffer = probe(512);
        std::size_t count = 0;
        {
            const anoesis::test::AllocationCounter counter;
            d.process(buffer.block());
            d.setAmount(9.0f);
            d.setDryWet(1.0f);
            d.setType(fx::DistortionType::decimate);
            d.process(buffer.block());
            d.setEnabled(false);
            d.process(buffer.block());
            d.setEnabled(true);
            d.process(buffer.block());
            count = counter.count();
        }
        CHECK(count == 0);
    }
}

TEST_CASE("Distortion: the lifecycle contract", "[distortion]")
{
    const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = 256, .numChannels = 2};
    for (const auto type : libraryTypes)
    {
        const auto make = [type]
        {
            fx::Distortion d;
            d.setType(type);
            d.setAmountImmediately(5.0f);
            d.setDryWetImmediately(0.8f);
            return d;
        };
        CHECK(anoesis::test::checkLifecycleContract(make, spec, 3000).passed());
    }
}
