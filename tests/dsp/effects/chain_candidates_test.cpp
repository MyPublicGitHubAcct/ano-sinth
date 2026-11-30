// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the master effects chain's stage-1 prototype (M1.7 task 8;
// docs/dsp/effects-chain.md): a fresh chain off and the input to the bit;
// the library's seven in Sylenth1's order; the structures the same to the
// bit; the output independent of the host's blocks (and the silence skip
// not); the latency each way; silence, at rest, no allocation and the
// lifecycle contract; and the shared domains on the effect prototypes.

#include "chain_candidates.hpp"
#include "chain_support.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>
#include <anoesis/test/measure.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace ch = anoesis::test::chain;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;

namespace
{

constexpr float rate = 48000.0f;
constexpr std::size_t maxBlock = 4096;
const ProcessSpec spec{.sampleRate = rate, .maxBlockSize = maxBlock, .numChannels = 2};

/// The settings spread: every value of every axis but the silence skip,
/// which is shown below to depend on the host's blocks.
const std::vector<ch::Settings>& spread()
{
    const ch::Settings defaults;
    static const std::vector<ch::Settings> s{
        defaults,
        {.structure = ch::Structure::slots},
        {.latency = ch::Latency::current},
        {.structure = ch::Structure::slots, .latency = ch::Latency::constant},
    };
    return s;
}

/// `x` delayed by `d` samples, the first `d` zero.
Buffer delayed(const Buffer& x, std::size_t d)
{
    Buffer y{x.numChannels(), x.numSamples()};
    for (std::size_t c = 0; c < x.numChannels(); ++c)
    {
        for (std::size_t i = d; i < x.numSamples(); ++i)
        {
            y.channel(c)[i] = x.channel(c)[i - d];
        }
    }
    return y;
}

/// The chain's phase delay at 100 Hz, in samples, with the oversampled
/// effects that `on` names switched on at Dry/Wet 0 (so the chain is linear:
/// each effect its round trip).
double measuredDelay(const ch::Settings& s, std::array<bool, ch::numOversampled> on)
{
    const anoesis::test::MonoProcess process = [&](std::span<const float> in)
    {
        ch::Chain chain{s};
        chain.distortion().setDryWetImmediately(0.0f);
        chain.phaser().setDryWetImmediately(0.0f);
        chain.chorus().setDryWetImmediately(0.0f);
        for (std::size_t i = 0; i < ch::numOversampled; ++i)
        {
            chain.setEnabledImmediately(static_cast<ch::Effect>(i), on[i]);
        }
        chain.prepare(spec);
        Buffer b{2, in.size()};
        std::ranges::copy(in, b.channel(0).begin());
        std::ranges::copy(in, b.channel(1).begin());
        auto out = ch::render(chain, b, 512);
        return std::vector<float>(out.channel(0).begin(), out.channel(0).end());
    };
    const double hz = 100.0;
    const auto r = anoesis::test::measureResponseAt(process, hz, rate);
    return -r.phaseRadians * static_cast<double>(rate) / (2.0 * std::numbers::pi * hz);
}

/// The largest |a - b| over every sample.
double maxDifference(const Buffer& a, const Buffer& b)
{
    double most = 0.0;
    for (std::size_t c = 0; c < a.numChannels(); ++c)
    {
        for (std::size_t i = 0; i < a.numSamples(); ++i)
        {
            most = std::max(most, std::abs(static_cast<double>(a.channel(c)[i]) - b.channel(c)[i]));
        }
    }
    return most;
}

/// The round trips' latencies (oversampling.md): 4.3035 at 4x, 3.1825 at 2x.
double expectedLatency(ch::Domains d)
{
    switch (d)
    {
    case ch::Domains::separate:
        return 4.3035 + 3.1825 + 3.1825;
    case ch::Domains::sharedPhaserChorus:
        return 4.3035 + 3.1825;
    case ch::Domains::sharedThree:
        break;
    }
    return 4.3035;
}

} // namespace

TEST_CASE("Chain candidates: a fresh chain is every effect off, and the input to the bit", "[chain]")
{
    const auto x = ch::probe(12000, rate);
    for (const auto& s : spread())
    {
        ch::Chain chain{s};
        for (std::size_t i = 0; i < ch::numEffects; ++i)
        {
            CHECK_FALSE(chain.enabled(static_cast<ch::Effect>(i)));
        }
        chain.prepare(spec);
        const auto y = ch::render(chain, x, 512);
        // Latency::constant: the input 10 samples late, to the bit.
        const std::size_t d = s.latency == ch::Latency::constant ? 10 : 0;
        CHECK(bitIdentical(y, delayed(x, d)));
        CHECK(chain.reportedLatencySamples() == d);
    }
}

TEST_CASE("Chain candidates: the library's seven in Sylenth1's order", "[chain]")
{
    const auto x = ch::probe(12000, rate);
    ch::Chain chain;
    ch::allOn(chain);
    chain.prepare(spec);
    const auto y = ch::render(chain, x, 512);

    // The same seven, configured the same way, run one after another.
    ch::Chain twin;
    ch::allOn(twin);
    twin.prepare(spec);
    const auto inOrder = [&](std::span<const std::size_t> order)
    {
        auto b = x;
        for (std::size_t pos = 0; pos < b.numSamples(); pos += 512)
        {
            const auto view = b.block().subBlock(pos, 512);
            for (const auto i : order)
            {
                switch (static_cast<ch::Effect>(i))
                {
                case ch::Effect::distortion:
                    twin.distortion().process(view);
                    break;
                case ch::Effect::phaser:
                    twin.phaser().process(view);
                    break;
                case ch::Effect::chorus:
                    twin.chorus().process(view);
                    break;
                case ch::Effect::eq:
                    twin.eq().process(view);
                    break;
                case ch::Effect::reverb:
                    twin.reverb().process(view);
                    break;
                case ch::Effect::delay:
                    twin.delay().process(view);
                    break;
                case ch::Effect::compressor:
                    twin.compressor().process(view);
                    break;
                }
            }
        }
        return b;
    };
    const std::array<std::size_t, 7> sylenth{0, 1, 2, 3, 4, 5, 6};
    CHECK(bitIdentical(y, inOrder(sylenth)));
    twin.reset();
    const std::array<std::size_t, 7> swapped{0, 1, 2, 3, 5, 4, 6}; // the delay before the reverb
    CHECK_FALSE(bitIdentical(y, inOrder(swapped)));
}

TEST_CASE("Chain candidates: typed members and virtual slots render the same, to the bit", "[chain]")
{
    const auto x = ch::probe(24000, rate);
    ch::Chain typed;
    ch::Chain slots{{.structure = ch::Structure::slots}};
    ch::allOn(typed);
    ch::allOn(slots);
    typed.prepare(spec);
    slots.prepare(spec);
    CHECK(bitIdentical(ch::render(typed, x, 37, ch::chainScript()), ch::render(slots, x, 37, ch::chainScript())));
}

TEST_CASE("Chain candidates: the output doesn't depend on the host's blocks", "[chain]")
{
    const auto x = ch::probe(24000, rate);
    for (const auto& s : spread())
    {
        const auto at = [&](std::size_t block)
        {
            ch::Chain chain{s};
            ch::allOn(chain);
            chain.prepare(spec);
            return ch::render(chain, x, block, ch::chainScript());
        };
        const auto reference = at(4096);
        CHECK(bitIdentical(reference, at(1)));
        CHECK(bitIdentical(reference, at(37)));
    }
}

TEST_CASE("Chain candidates: across a long silence, the blocks change the output below FLT_MIN only", "[chain]")
{
    // A finding, pinned (effects-chain.md, table 6): the library's
    // Oversampler and the EQ flush their states once per host block, so in
    // a decay to silence a state is zeroed at a block-dependent sample. The
    // differences stay below 1e-36 (-720 dB); the reverb, the delay and the
    // compressor flush every sample, and are exact.
    const auto x = ch::probe(48000, rate, 30000);
    for (std::size_t e = 0; e < ch::numEffects; ++e)
    {
        const auto at = [&](std::size_t block)
        {
            ch::Chain chain;
            ch::configureKnobs(chain);
            chain.setEnabledImmediately(static_cast<ch::Effect>(e), true);
            chain.prepare(spec);
            return ch::render(chain, x, block);
        };
        const auto difference = maxDifference(at(4096), at(37));
        CHECK(difference < 1e-36);
        CHECK((difference > 0.0) == (e <= static_cast<std::size_t>(ch::Effect::eq)));
    }
}

TEST_CASE("Chain candidates: skipping an effect at rest makes the output depend on the host's blocks", "[chain]")
{
    // A finding, pinned: the phaser's LFO (and every ramp and clock) stands
    // still while skipped, and whether a block is skipped depends on where
    // the host's blocks fall around the silence.
    const auto x = ch::probe(48000, rate, 30000);
    const auto at = [&](ch::Silence silence, std::size_t block)
    {
        ch::Chain chain{{.silence = silence}};
        ch::configureKnobs(chain);
        chain.phaser().setFeedbackImmediately(0.0f);
        chain.setEnabledImmediately(ch::Effect::phaser, true);
        chain.prepare(spec);
        return ch::render(chain, x, block);
    };
    CHECK(maxDifference(at(ch::Silence::process, 4096), at(ch::Silence::process, 37)) < 1e-36);
    CHECK(maxDifference(at(ch::Silence::skipAtRest, 4096), at(ch::Silence::skipAtRest, 37)) > 1e-3);
}

TEST_CASE("Chain candidates: the latency, measured, and what is reported", "[chain]")
{
    const std::vector<std::array<bool, ch::numOversampled>> combos{
        {false, false, false},
        {true, false, false},
        {false, true, true},
        {true, true, true},
    };
    for (const auto& on : combos)
    {
        const ch::Settings unreported;
        ch::Chain chain;
        for (std::size_t i = 0; i < ch::numOversampled; ++i)
        {
            chain.setEnabledImmediately(static_cast<ch::Effect>(i), on[i]);
        }
        chain.prepare(spec);
        // The round trips' phase delay at 100 Hz is their DC latency within
        // 0.01 samples (oversampling.md).
        CHECK_THAT(measuredDelay(unreported, on), WithinAbs(chain.latencySamples(), 0.01));
        CHECK(chain.reportedLatencySamples() == 0);

        ch::Chain current{{.latency = ch::Latency::current}};
        for (std::size_t i = 0; i < ch::numOversampled; ++i)
        {
            current.setEnabledImmediately(static_cast<ch::Effect>(i), on[i]);
        }
        current.prepare(spec);
        CHECK(current.reportedLatencySamples() == static_cast<std::size_t>(std::lround(chain.latencySamples())));

        // Constant: within the round trips' fractions (0.30 + 0.18 + 0.18)
        // of 10 samples, whatever is on.
        const ch::Settings constant{.latency = ch::Latency::constant};
        CHECK_THAT(measuredDelay(constant, on), WithinAbs(10.0, 0.67));
    }
}

TEST_CASE("Chain candidates: silence, at rest, no allocation and the lifecycle", "[chain]")
{
    for (const auto& s : spread())
    {
        ch::Chain chain{s};
        ch::allOn(chain);
        chain.reverb().setSizeImmediately(0.0f);
        chain.delay().setFeedbackImmediately(0.0f);
        chain.prepare(spec);
        const Buffer silence{2, 4800};
        CHECK(bitIdentical(ch::render(chain, silence, 512), silence));

        // After a signal: at rest within 8 s (the delay's 4 s lines and the
        // reverb's shortest tail).
        static_cast<void>(ch::render(chain, ch::probe(4800, rate), 512));
        std::size_t blocks = 0;
        Buffer quiet{2, 512};
        while (!chain.isAtRest() && blocks < 750)
        {
            quiet.block().clear();
            chain.process(quiet.block());
            ++blocks;
        }
        CHECK(chain.isAtRest());

        ch::Chain moving{s};
        ch::allOn(moving);
        moving.prepare(spec);
        auto x = ch::probe(24000, rate);
        const auto& script = ch::chainScript();
        std::size_t allocations = 0;
        {
            const anoesis::test::AllocationCounter counter;
            x = ch::render(moving, std::move(x), 37, script);
            allocations = counter.count();
        }
        CHECK(allocations == 0);

        const auto result = anoesis::test::checkLifecycleContract([&] { return ch::Chain{s}; }, spec, 9000);
        CHECK(result.passed());
    }
}

TEST_CASE("Chain candidates: the shared domains", "[chain]")
{
    const auto x = ch::probe(12000, rate);
    for (const auto d : {ch::Domains::separate, ch::Domains::sharedPhaserChorus, ch::Domains::sharedThree})
    {
        {
            ch::Front off{d};
            off.prepare(spec);
            CHECK(bitIdentical(ch::render(off, x, 512), x));
            CHECK(off.latencySamples() <= 0.0f);
        }
        const auto at = [&](std::size_t block)
        {
            ch::Front front{d};
            ch::configureFrontKnobs(front);
            for (std::size_t i = 0; i < ch::numOversampled; ++i)
            {
                front.setEnabledImmediately(static_cast<ch::Effect>(i), true);
            }
            front.prepare(spec);
            const std::vector<ch::Event<ch::Front>> script{
                {.at = 2000, .apply = [](ch::Front& f) { f.setEnabled(ch::Effect::phaser, false); }},
                {.at = 2600, .apply = [](ch::Front& f) { f.setEnabled(ch::Effect::chorus, false); }},
                {.at = 3500, .apply = [](ch::Front& f) { f.setEnabled(ch::Effect::distortion, false); }},
                {.at = 6000, .apply = [](ch::Front& f) { f.setEnabled(ch::Effect::chorus, true); }},
                {.at = 6100, .apply = [](ch::Front& f) { f.setEnabled(ch::Effect::distortion, true); }},
            };
            return ch::render(front, x, block, script);
        };
        const auto reference = at(4096);
        CHECK(bitIdentical(reference, at(1)));
        CHECK(bitIdentical(reference, at(37)));

        ch::Front all{d};
        for (std::size_t i = 0; i < ch::numOversampled; ++i)
        {
            all.setEnabledImmediately(static_cast<ch::Effect>(i), true);
        }
        all.prepare(spec);
        CHECK_THAT(all.latencySamples(), WithinAbs(expectedLatency(d), 0.01));
    }
    // Separate is the three prototypes one after another, as built.
    ch::Front front;
    ch::configureFrontKnobs(front);
    for (std::size_t i = 0; i < ch::numOversampled; ++i)
    {
        front.setEnabledImmediately(static_cast<ch::Effect>(i), true);
    }
    front.prepare(spec);
    anoesis::test::distortion::Distortion dist;
    anoesis::test::phaser::Phaser ph;
    anoesis::test::chorus::Chorus cho;
    struct Three
    {
        anoesis::test::distortion::Distortion* d = nullptr;
        anoesis::test::phaser::Phaser* p = nullptr;
        anoesis::test::chorus::Chorus* c = nullptr;
        [[nodiscard]] anoesis::test::distortion::Distortion& distortion() const noexcept
        {
            return *d;
        }
        [[nodiscard]] anoesis::test::phaser::Phaser& phaser() const noexcept
        {
            return *p;
        }
        [[nodiscard]] anoesis::test::chorus::Chorus& chorus() const noexcept
        {
            return *c;
        }
    };
    Three three{.d = &dist, .p = &ph, .c = &cho};
    ch::configureFrontKnobs(three);
    dist.prepare(spec);
    ph.prepare(spec);
    cho.prepare(spec);
    auto manual = x;
    for (std::size_t pos = 0; pos < manual.numSamples(); pos += 512)
    {
        const auto view = manual.block().subBlock(pos, 512);
        dist.process(view);
        ph.process(view);
        cho.process(view);
    }
    CHECK(bitIdentical(ch::render(front, x, 512), manual));
}
