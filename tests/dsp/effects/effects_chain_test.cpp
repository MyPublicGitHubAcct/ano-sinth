// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Tests of the library's master effects chain (M1.7 task 8, stage 2;
// docs/dsp/effects-chain.md#as-built): the decided settings pinned, the
// concept every effect meets, and dsp::effects::MasterEffects bit for bit
// the stage-1 prototype in its decided settings (chain_candidates.hpp,
// Settings{}) at host blocks 1, 37 and 4096 at three rates, three knob sets,
// through a script, with the undecided candidates each told apart; a fresh
// chain off and the input to the bit; every effect alone and the chain
// exact across a long silence at any block size (the flush on a grid);
// silence, at rest, the latency, no allocation and the lifecycle contract.

#include "chain_candidates.hpp"
#include "chain_support.hpp"

#include "../support/allocation_counter.hpp"

#include <anoesis/dsp/effects/effects_chain.hpp>

#include <anoesis/test/buffer.hpp>
#include <anoesis/test/lifecycle.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace fx = anoesis::dsp::effects;
namespace ch = anoesis::test::chain;
using anoesis::dsp::ProcessSpec;
using anoesis::test::bitIdentical;
using anoesis::test::Buffer;
using Catch::Matchers::WithinAbs;

namespace
{

ProcessSpec specAt(float rate)
{
    return {.sampleRate = rate, .maxBlockSize = 4096, .numChannels = 2};
}

/// The library's chain with the prototype's accessors, so one script and
/// one set of knobs drive both.
class Library
{
public:
    [[nodiscard]] fx::Distortion& distortion() noexcept
    {
        return chain.get<fx::Distortion>();
    }
    [[nodiscard]] fx::Phaser& phaser() noexcept
    {
        return chain.get<fx::Phaser>();
    }
    [[nodiscard]] fx::Chorus& chorus() noexcept
    {
        return chain.get<fx::Chorus>();
    }
    [[nodiscard]] fx::Equalizer& eq() noexcept
    {
        return chain.get<fx::Equalizer>();
    }
    [[nodiscard]] fx::Reverb& reverb() noexcept
    {
        return chain.get<fx::Reverb>();
    }
    [[nodiscard]] fx::Delay& delay() noexcept
    {
        return chain.get<fx::Delay>();
    }
    [[nodiscard]] fx::Compressor& compressor() noexcept
    {
        return chain.get<fx::Compressor>();
    }
    void setEnabled(ch::Effect e, bool on) noexcept
    {
        each(e, [on](auto& fxe) { fxe.setEnabled(on); });
    }
    void setEnabledImmediately(ch::Effect e, bool on) noexcept
    {
        each(e, [on](auto& fxe) { fxe.setEnabledImmediately(on); });
    }
    [[nodiscard]] bool enabled(ch::Effect e) noexcept
    {
        bool on = false;
        each(e, [&on](auto& fxe) { on = fxe.enabled(); });
        return on;
    }
    void prepare(const ProcessSpec& spec)
    {
        chain.prepare(spec);
    }
    void reset() noexcept
    {
        chain.reset();
    }
    void process(const anoesis::dsp::AudioBlock& block) noexcept
    {
        chain.process(block);
    }

    fx::MasterEffects chain;

private:
    template <typename F>
    void each(ch::Effect e, const F& f) noexcept
    {
        switch (e)
        {
        case ch::Effect::distortion:
            f(distortion());
            break;
        case ch::Effect::phaser:
            f(phaser());
            break;
        case ch::Effect::chorus:
            f(chorus());
            break;
        case ch::Effect::eq:
            f(eq());
            break;
        case ch::Effect::reverb:
            f(reverb());
            break;
        case ch::Effect::delay:
            f(delay());
            break;
        case ch::Effect::compressor:
            f(compressor());
            break;
        }
    }
};

enum class Knobs : std::uint8_t
{
    moderate,
    top,
    bottom,
};

/// Every knob at the moderate setting, at its top (or past it), or at its
/// bottom (or past it).
template <typename C>
void configure(C& c, Knobs k)
{
    ch::configureKnobs(c);
    if (k == Knobs::top)
    {
        c.distortion().setAmountImmediately(12.0f);
        c.distortion().setDryWetImmediately(1.5f);
        c.phaser().setCenterImmediately(10.0f);
        c.phaser().setSpreadImmediately(10.0f);
        c.phaser().setFeedbackImmediately(1.0f);
        c.phaser().setDryWetImmediately(1.0f);
        c.chorus().setDelayImmediately(60.0f);
        c.chorus().setDepthImmediately(1.0f);
        c.chorus().setFeedbackImmediately(1.0f);
        c.chorus().setDryWetImmediately(1.0f);
        c.eq().setBassImmediately(15.0f);
        c.eq().setTrebleImmediately(20.0f);
        c.reverb().setSizeImmediately(1.0f);
        c.reverb().setDryWetImmediately(1.0f);
        c.delay().setFeedbackImmediately(1.0f);
        c.delay().setDryWetImmediately(1.0f);
        c.compressor().setThresholdDbImmediately(-30.0f);
        c.compressor().setRatioImmediately(100.0f);
    }
    else if (k == Knobs::bottom)
    {
        c.distortion().setAmountImmediately(-1.0f);
        c.distortion().setDryWetImmediately(0.0f);
        c.phaser().setCenterImmediately(0.0f);
        c.phaser().setFeedbackImmediately(0.0f);
        c.chorus().setDelayImmediately(0.0f);
        c.chorus().setDepthImmediately(0.0f);
        c.chorus().setFeedbackImmediately(0.0f);
        c.eq().setBassImmediately(-3.0f);
        c.eq().setTrebleImmediately(0.0f);
        c.reverb().setSizeImmediately(0.0f);
        c.reverb().setDryWetImmediately(0.0f);
        c.delay().setFeedbackImmediately(0.0f);
        c.compressor().setThresholdDbImmediately(0.0f);
        c.compressor().setRatioImmediately(1.0f);
    }
    for (std::size_t i = 0; i < ch::numEffects; ++i)
    {
        c.setEnabledImmediately(static_cast<ch::Effect>(i), true);
    }
}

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

} // namespace

TEST_CASE("Effects chain: the prototype's Settings{} is the decision", "[effects-chain]")
{
    const ch::Settings decided;
    CHECK(decided.structure == ch::Structure::typed);
    CHECK(decided.latency == ch::Latency::unreported);
    CHECK(decided.silence == ch::Silence::process);
}

TEST_CASE("Effects chain: every effect meets the concept, in Sylenth1's order", "[effects-chain]")
{
    STATIC_REQUIRE(fx::ChainEffect<fx::Distortion>);
    STATIC_REQUIRE(fx::ChainEffect<fx::Phaser>);
    STATIC_REQUIRE(fx::ChainEffect<fx::Chorus>);
    STATIC_REQUIRE(fx::ChainEffect<fx::Equalizer>);
    STATIC_REQUIRE(fx::ChainEffect<fx::Reverb>);
    STATIC_REQUIRE(fx::ChainEffect<fx::Delay>);
    STATIC_REQUIRE(fx::ChainEffect<fx::Compressor>);
    STATIC_REQUIRE(anoesis::dsp::BlockProcessor<fx::MasterEffects>);
    STATIC_REQUIRE(fx::MasterEffects::size == 7);
    fx::MasterEffects m;
    CHECK(&m.get<0>() == &m.get<fx::Distortion>());
    CHECK(&m.get<1>() == &m.get<fx::Phaser>());
    CHECK(&m.get<2>() == &m.get<fx::Chorus>());
    CHECK(&m.get<3>() == &m.get<fx::Equalizer>());
    CHECK(&m.get<4>() == &m.get<fx::Reverb>());
    CHECK(&m.get<5>() == &m.get<fx::Delay>());
    CHECK(&m.get<6>() == &m.get<fx::Compressor>());
}

TEST_CASE("Effects chain: a fresh chain is every effect off, and the input to the bit", "[effects-chain]")
{
    Library lib;
    for (std::size_t i = 0; i < ch::numEffects; ++i)
    {
        CHECK_FALSE(lib.enabled(static_cast<ch::Effect>(i)));
    }
    lib.prepare(specAt(48000.0f));
    CHECK(lib.chain.isAtRest());
    CHECK_THAT(lib.chain.latencySamples(), WithinAbs(0.0, 0.0));
    const auto x = ch::probe(9600, 48000.0f);
    CHECK(bitIdentical(ch::render(lib, x, 512), x));

    // Not because it does nothing: each effect switched on alone changes it.
    for (std::size_t i = 0; i < ch::numEffects; ++i)
    {
        Library one;
        ch::configureKnobs(one);
        one.setEnabledImmediately(static_cast<ch::Effect>(i), true);
        one.prepare(specAt(48000.0f));
        INFO("effect " << i);
        CHECK_FALSE(bitIdentical(ch::render(one, x, 512), x));
    }
}

TEST_CASE("Effects chain: bit for bit the prototype's decided settings at host blocks 1, 37 and 4096",
          "[effects-chain]")
{
    for (const float rate : {44100.0f, 48000.0f, 96000.0f})
    {
        const auto x = ch::probe(24000, rate);
        for (const auto k : {Knobs::moderate, Knobs::top, Knobs::bottom})
        {
            ch::Chain proto;
            configure(proto, k);
            proto.prepare(specAt(rate));
            const auto expected = ch::render(proto, x, 4096, ch::chainScript<ch::Chain>());
            for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{4096}})
            {
                Library lib;
                configure(lib, k);
                lib.prepare(specAt(rate));
                CHECK(bitIdentical(ch::render(lib, x, block, ch::chainScript<Library>()), expected));
            }
        }
    }
}

TEST_CASE("Effects chain: across a long silence, every effect alone and the chain are exact at any block size",
          "[effects-chain]")
{
    // The flush on a grid (decided): the Oversampler's and the EQ's states
    // are flushed every 64 host samples counted from reset(), not at each
    // block's end, so a decay to silence is the same whatever the blocks.
    const auto x = ch::probe(48000, 48000.0f, 30000);
    for (std::size_t e = 0; e <= ch::numEffects; ++e)
    {
        const auto at = [&](std::size_t block)
        {
            Library lib;
            ch::configureKnobs(lib);
            for (std::size_t i = 0; i < ch::numEffects; ++i)
            {
                lib.setEnabledImmediately(static_cast<ch::Effect>(i), e == ch::numEffects || i == e);
            }
            lib.prepare(specAt(48000.0f));
            return ch::render(lib, x, block);
        };
        INFO("effect " << e << " (" << ch::numEffects << ": the chain)");
        const auto reference = at(4096);
        REQUIRE_FALSE(bitIdentical(reference, x)); // the effect is heard
        CHECK(bitIdentical(reference, at(1)));
        CHECK(bitIdentical(reference, at(37)));
        CHECK(bitIdentical(reference, at(64)));
    }
}

TEST_CASE("Effects chain: the undecided candidates are told apart", "[effects-chain]")
{
    const float rate = 48000.0f;
    const auto x = ch::probe(24000, rate);
    Library lib;
    ch::allOn(lib);
    lib.prepare(specAt(rate));
    const auto y = ch::render(lib, x, 37, ch::chainScript<Library>());

    const auto prototype = [&](const ch::Settings& s)
    {
        ch::Chain c{s};
        ch::allOn(c);
        c.prepare(specAt(rate));
        return ch::render(c, x, 37, ch::chainScript<ch::Chain>());
    };
    // The decided setting matches on the same input; slots are the same by
    // design (typed and slots differ only in how they call).
    const ch::Settings decided;
    REQUIRE(bitIdentical(y, prototype(decided)));
    CHECK(bitIdentical(y, prototype({.structure = ch::Structure::slots})));
    CHECK_FALSE(bitIdentical(y, prototype({.latency = ch::Latency::constant})));
    {
        // The skip needs a silence long enough for an effect to come to rest.
        const auto gap = ch::probe(48000, rate, 30000);
        const auto longSilence = [&](const ch::Settings& s)
        {
            ch::Chain c{s};
            ch::configureKnobs(c);
            c.phaser().setFeedbackImmediately(0.0f);
            c.setEnabledImmediately(ch::Effect::phaser, true);
            c.prepare(specAt(rate));
            return ch::render(c, gap, 37);
        };
        Library one;
        ch::configureKnobs(one);
        one.phaser().setFeedbackImmediately(0.0f);
        one.setEnabledImmediately(ch::Effect::phaser, true);
        one.prepare(specAt(rate));
        const auto z = ch::render(one, gap, 37);
        REQUIRE(bitIdentical(z, longSilence(decided)));
        CHECK_FALSE(bitIdentical(z, longSilence({.silence = ch::Silence::skipAtRest})));
    }

    // The delay before the reverb, and the compressor left out.
    const auto inOrder = [&](std::span<const std::size_t> order)
    {
        Library twin;
        ch::allOn(twin);
        twin.prepare(specAt(rate));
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
    Library plain;
    ch::allOn(plain);
    plain.prepare(specAt(rate));
    const auto unscripted = ch::render(plain, x, 512);
    const std::array<std::size_t, 7> sylenth{0, 1, 2, 3, 4, 5, 6};
    REQUIRE(bitIdentical(unscripted, inOrder(sylenth)));
    const std::array<std::size_t, 7> swapped{0, 1, 2, 3, 5, 4, 6};
    CHECK_FALSE(bitIdentical(unscripted, inOrder(swapped)));
    const std::array<std::size_t, 6> noCompressor{0, 1, 2, 3, 4, 5};
    CHECK_FALSE(bitIdentical(unscripted, inOrder(noCompressor)));

    // The effects' own default (on) at construction: a chain that didn't
    // switch them off is no longer the input when fresh.
    std::tuple<fx::Distortion, fx::Phaser, fx::Chorus, fx::Equalizer, fx::Reverb, fx::Delay, fx::Compressor> defaults;
    std::apply([&](auto&... e) { (e.prepare(specAt(rate)), ...); }, defaults);
    auto b = x;
    for (std::size_t pos = 0; pos < b.numSamples(); pos += 512)
    {
        const auto view = b.block().subBlock(pos, 512);
        std::apply([&](auto&... e) { (e.process(view), ...); }, defaults);
    }
    Library fresh;
    fresh.prepare(specAt(rate));
    const auto freshOut = ch::render(fresh, x, 512);
    REQUIRE(bitIdentical(freshOut, x));
    CHECK_FALSE(bitIdentical(freshOut, b));
}

TEST_CASE("Effects chain: silence, at rest, the latency, no allocation and the lifecycle", "[effects-chain]")
{
    const auto spec = specAt(48000.0f);
    {
        Library lib;
        ch::allOn(lib);
        lib.reverb().setSizeImmediately(0.0f);
        lib.delay().setFeedbackImmediately(0.0f);
        lib.prepare(spec);
        const Buffer silence{2, 4800};
        CHECK(bitIdentical(ch::render(lib, silence, 512), silence));
        CHECK(lib.chain.isAtRest());

        static_cast<void>(ch::render(lib, ch::probe(4800, 48000.0f), 512));
        CHECK_FALSE(lib.chain.isAtRest());
        Buffer quiet{2, 512};
        std::size_t blocks = 0;
        while (!lib.chain.isAtRest() && blocks < 750)
        {
            quiet.block().clear();
            lib.process(quiet.block());
            ++blocks;
        }
        CHECK(lib.chain.isAtRest());
        CHECK(blocks > 100); // the delay's 4 s lines, at least
    }
    {
        // The latency: the sum of the oversampled effects that are on.
        Library lib;
        lib.prepare(spec);
        const float d = lib.distortion().latencySamples();
        const float p = lib.phaser().latencySamples();
        const float c = lib.chorus().latencySamples();
        CHECK(d > 4.0f);
        CHECK(p > 3.0f);
        lib.setEnabledImmediately(ch::Effect::distortion, true);
        CHECK_THAT(lib.chain.latencySamples(), WithinAbs(d, 0.0));
        lib.setEnabledImmediately(ch::Effect::eq, true);
        lib.setEnabledImmediately(ch::Effect::reverb, true);
        CHECK_THAT(lib.chain.latencySamples(), WithinAbs(d, 0.0));
        lib.setEnabledImmediately(ch::Effect::phaser, true);
        lib.setEnabledImmediately(ch::Effect::chorus, true);
        CHECK_THAT(lib.chain.latencySamples(), WithinAbs(d + p + c, 1e-6));
        lib.setEnabled(ch::Effect::distortion, false);
        CHECK_THAT(lib.chain.latencySamples(), WithinAbs(p + c, 1e-6));
    }
    {
        Library lib;
        ch::allOn(lib);
        lib.prepare(spec);
        auto x = ch::probe(24000, 48000.0f);
        const auto& script = ch::chainScript<Library>();
        std::size_t allocations = 0;
        {
            const anoesis::test::AllocationCounter counter;
            x = ch::render(lib, std::move(x), 37, script);
            allocations = counter.count();
        }
        CHECK(allocations == 0);
    }
    {
        const auto result = anoesis::test::checkLifecycleContract(
            []
            {
                fx::MasterEffects m;
                m.get<fx::Distortion>().setEnabledImmediately(true);
                m.get<fx::Chorus>().setEnabledImmediately(true);
                m.get<fx::Reverb>().setEnabledImmediately(true);
                m.get<fx::Delay>().setEnabledImmediately(true);
                return m;
            },
            spec, 9000);
        CHECK(result.passed());
    }
    {
        // Silence in at rest gives exact silence out, and the chain at rest
        // on a fresh prepare whatever is on.
        Library lib;
        ch::allOn(lib);
        lib.prepare(spec);
        CHECK(lib.chain.isAtRest());
        const Buffer silence{2, 2048};
        CHECK(maxDifference(ch::render(lib, silence, 64), silence) <= 0.0);
    }
}
