// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The plugin's contract with its host as decided (M1.12 task 1, stage 2;
// docs/plugin/host-contract.md#as-built): the tail the current patch's own,
// computed when the host asks, never under the engine's and no more than
// twice it; the processor answering it from its rows and the host's tempo.

#include "host_contract.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include "bench_patches.hpp"
#include "tail_candidates.hpp"

#include <anoesis/dsp/effects/reverb.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

namespace
{

namespace io = anoesis::interop;
namespace rd = anoesis::test::render;
namespace fx = anoesis::dsp::effects;
using anoesis::dsp::engine::Param;
using brutalis::tailHeadroomDb;
using brutalis::tailMarginSeconds;
using brutalis::TailPatch;
using brutalis::tailSeconds;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

/// A tail's seconds to 1 ns: the laws are float.
constexpr double tolerance = 1e-6;

/// The patch's settings as the tail reads them, from the engine's fresh state.
TailPatch tailPatchOf(const rd::BenchPatch& patch)
{
    TailPatch t;
    for (const auto& s : patch.base.patch)
    {
        t.set(s.param, s.index, s.value);
    }
    return t;
}

/// Renders `patch` past the tail it reports: never under the engine's time
/// to -120 dBFS from its keys' release, and no more than twice it (and
/// 0.25 s, for patches that stop at once). At 1x: the time barely depends on
/// the factor, and it halves the render.
void checkBound(const rd::BenchPatch& patch)
{
    const double bound = tailSeconds(tailPatchOf(patch), patch.base.bpm);
    const auto tail = rd::measureTail(patch, {.factor = 1, .holdSeconds = 1.0, .capSeconds = bound + 1.0});
    std::cout << patch.base.name << ": " << tail.above120 << " s measured, " << bound << " s reported\n";
    CAPTURE(patch.base.name, tail.above120, bound);
    CHECK(tail.above120 <= bound);
    CHECK(bound <= (2.0 * tail.above120) + 0.25);
}

/// `patch` with both delay times 0.1 s, renamed: the delay's echoes, and so
/// its tail, a tenth as long, for a test the gate can run.
rd::BenchPatch withShortDelay(rd::BenchPatch patch)
{
    patch.base.name += ", the delay at 0.1 s";
    for (const std::uint8_t side : {std::uint8_t{0}, std::uint8_t{1}})
    {
        patch.base.patch.push_back({.param = Param::delayTime, .index = side, .value = 0.1f});
    }
    return patch;
}

/// A play head that reports a tempo.
class PlayHead final : public juce::AudioPlayHead
{
public:
    [[nodiscard]] juce::Optional<PositionInfo> getPosition() const override
    {
        return info;
    }
    PositionInfo info;
};

/// Sets row `id` to `value`, in its own range, as a host would.
void setRow(const brutalis::PluginProcessor& p, std::string_view id, float value)
{
    const auto row = brutalis::rowIndex(id);
    REQUIRE(row.has_value());
    auto& parameter = p.parameter(row.value_or(0));
    parameter.setValueNotifyingHost(io::normalise(parameter.spec(), value));
}

} // namespace

TEST_CASE("The tail: the engine's fresh state is the margin alone", "[contract]")
{
    CHECK_THAT(tailSeconds(TailPatch{}, 120.0), WithinAbs(tailMarginSeconds, tolerance));
}

TEST_CASE("The tail: the longer amp release", "[contract]")
{
    TailPatch p;
    p.set(Param::ampRelease, 0, 3.0f);
    p.set(Param::ampRelease, 1, 5.0f);
    CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(5.0 + tailMarginSeconds, tolerance));
    p.set(Param::ampRelease, 0, 7.0f);
    CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(7.0 + tailMarginSeconds, tolerance));
}

TEST_CASE("The tail: the reverb falls the headroom less its wet level at its Size's T60, after its PreDelay",
          "[contract]")
{
    TailPatch p;
    p.set(Param::reverbOn, 0, 1.0f);
    p.set(Param::reverbSize, 0, 1.0f);
    p.set(Param::reverbPredelay, 0, 100.0f);
    p.set(Param::reverbMix, 0, 1.0f);
    const double t60 = fx::reverbDecaySecondsFor(1.0f);
    CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(0.1 + (t60 * tailHeadroomDb / 60.0) + tailMarginSeconds, tolerance));
    SECTION("half wet: equal power, 3 dB less to fall")
    {
        p.set(Param::reverbMix, 0, 0.5f);
        const double fall = tailHeadroomDb + (20.0 * std::log10(std::sqrt(0.5)));
        CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(0.1 + (t60 * fall / 60.0) + tailMarginSeconds, tolerance));
    }
    SECTION("dry, or off, adds nothing")
    {
        auto dry = p;
        dry.set(Param::reverbMix, 0, 0.0f);
        CHECK_THAT(tailSeconds(dry, 120.0), WithinAbs(tailMarginSeconds, tolerance));
        p.set(Param::reverbOn, 0, 0.0f);
        CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(tailMarginSeconds, tolerance));
    }
}

TEST_CASE("The tail: the delay's echoes at k = 0.9 x Feedback, at its longer time", "[contract]")
{
    TailPatch p;
    p.set(Param::delayOn, 0, 1.0f);
    p.set(Param::delaySync, 0, 0.0f);
    p.set(Param::delayTime, 0, 0.5f);
    p.set(Param::delayTime, 1, 1.0f);
    p.set(Param::delayFeedback, 0, 1.0f);
    p.set(Param::delayMix, 0, 1.0f);
    // Each echo 0.915 dB under the one before: the first, and 145 more.
    const double echoes = 1.0 + std::ceil(tailHeadroomDb / (-20.0 * std::log10(0.9)));
    CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(echoes + tailMarginSeconds, tolerance));
    SECTION("no feedback: one echo")
    {
        p.set(Param::delayFeedback, 0, 0.0f);
        CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(1.0 + tailMarginSeconds, tolerance));
    }
    SECTION("synced: the note at the host's tempo, 120 BPM for one the engine wouldn't take")
    {
        p.set(Param::delayFeedback, 0, 0.0f);
        p.set(Param::delaySync, 0, 1.0f);
        p.set(Param::delaySyncTime, 0, 15.0f); // 1/2
        p.set(Param::delaySyncTime, 1, 0.0f);  // 1/64
        CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(1.0 + tailMarginSeconds, tolerance));
        CHECK_THAT(tailSeconds(p, 60.0), WithinAbs(2.0 + tailMarginSeconds, tolerance));
        CHECK_THAT(tailSeconds(p, 0.0), WithinAbs(1.0 + tailMarginSeconds, tolerance));
        CHECK_THAT(tailSeconds(p, std::nan("")), WithinAbs(1.0 + tailMarginSeconds, tolerance));
    }
    SECTION("held to the line's 4 s")
    {
        p.set(Param::delayFeedback, 0, 0.0f);
        p.set(Param::delaySync, 0, 1.0f);
        p.set(Param::delaySyncTime, 0, 15.0f);
        CHECK_THAT(tailSeconds(p, 1.0), WithinAbs(fx::delayMaxSeconds + tailMarginSeconds, tolerance));
    }
}

TEST_CASE("The tail: only its parameters are read", "[contract]")
{
    CHECK(TailPatch::reads(Param::reverbSize));
    CHECK(TailPatch::reads(Param::delaySyncTime));
    CHECK_FALSE(TailPatch::reads(Param::reverbDamp));
    CHECK_FALSE(TailPatch::reads(Param::cutoff));
    TailPatch p;
    p.set(Param::cutoff, 0, 1.0f);
    CHECK_THAT(tailSeconds(p, 120.0), WithinAbs(tailMarginSeconds, tolerance));
}

TEST_CASE("The tail is never under the engine's time to -120 dBFS, nor more than twice it: the representative patches",
          "[contract][render]")
{
    for (const auto& patch : rd::benchmarkPatches())
    {
        checkBound(patch);
    }
}

TEST_CASE("The tail is never under the engine's, nor more than twice it: init-patch's longest, the delay at 0.1 s",
          "[contract][render]")
{
    const auto patches = rd::benchmarkPatches();
    const auto* init = rd::findPatch(patches, "init-patch");
    REQUIRE(init != nullptr);
    const auto longest = rd::longestTails(*init);
    checkBound(longest[0]);
    checkBound(longest[1]);
    checkBound(withShortDelay(longest[2]));
    checkBound(withShortDelay(longest[3]));
}

// The one case the reverb through the delay outlasts both alone: the two
// falling at one rate, so each echo's reverb overlaps the next and the sum
// falls more slowly than either. The delay at 0.1 s and Feedback 100 % loses
// 20 log10(1 / 0.9) = 0.915 dB an echo, 9.15 dB/s; Size 0.83 gives the
// reverb T60 60 / 9.15 = 6.56 s.
TEST_CASE("The tail is never under the engine's, nor more than twice it: the reverb and the delay at one rate",
          "[contract][render]")
{
    const auto patches = rd::benchmarkPatches();
    const auto* init = rd::findPatch(patches, "init-patch");
    REQUIRE(init != nullptr);
    auto patch = withShortDelay(rd::longestTails(*init)[2]);
    patch.base.name += ", the reverb at Size 0.83";
    for (const auto& setting : {
             rd::Setting{.param = Param::reverbOn, .index = 0, .value = 1.0f},
             rd::Setting{.param = Param::reverbSize, .index = 0, .value = 0.83f},
             rd::Setting{.param = Param::reverbMix, .index = 0, .value = 1.0f},
         })
    {
        patch.base.patch.push_back(setting);
    }
    checkBound(patch);
}

// Everything with all three is left to the hand-run case below: its 16
// voices through a 25 s release take minutes in a debug build, and
// init-patch's all three covers what they add.
TEST_CASE("The tail is never under the engine's, nor more than twice it: everything's delay, at 0.1 s",
          "[contract][render]")
{
    const auto patches = rd::benchmarkPatches();
    const auto* everything = rd::findPatch(patches, "everything");
    REQUIRE(everything != nullptr);
    checkBound(withShortDelay(rd::longestTails(*everything)[2]));
}

// Table 3's longest tails as measured, the delay at 1 s: about 5 minutes in
// a debug build, so run by hand (docs/plugin/host-contract.md#as-built).
TEST_CASE("The tail is never under the engine's, nor more than twice it: table 3's longest, the delay at 1 s",
          "[.][tail-bound]")
{
    const auto patches = rd::benchmarkPatches();
    for (const auto* name : {"init-patch", "everything"})
    {
        const auto* patch = rd::findPatch(patches, name);
        REQUIRE(patch != nullptr);
        for (const auto& variant : rd::longestTails(*patch))
        {
            checkBound(variant);
        }
    }
}

TEST_CASE("The plugin reports its rows' tail, at the host's tempo", "[contract]")
{
    brutalis::PluginProcessor p;
    setRow(p, "amp_env.a.release", 0.0f);
    setRow(p, "amp_env.b.release", 0.0f);
    setRow(p, "fx.delay.on", 0.0f);
    setRow(p, "fx.reverb.on", 0.0f);
    CHECK_THAT(p.getTailLengthSeconds(), WithinAbs(tailMarginSeconds, tolerance));

    setRow(p, "fx.reverb.on", 1.0f);
    setRow(p, "fx.reverb.size", 10.0f);
    setRow(p, "fx.reverb.predelay", 0.0f);
    setRow(p, "fx.reverb.mix", 100.0f);
    const double reverb = fx::reverbDecaySecondsFor(1.0f) * tailHeadroomDb / 60.0;
    CHECK_THAT(p.getTailLengthSeconds(), WithinRel(reverb + tailMarginSeconds, tolerance));

    // A synced delay at 1/2, no feedback: one echo, at the tempo the host
    // last gave.
    setRow(p, "fx.reverb.on", 0.0f);
    setRow(p, "fx.delay.on", 1.0f);
    setRow(p, "tempo.sync", 1.0f);
    setRow(p, "fx.delay.time_l", 1.0f);
    setRow(p, "fx.delay.time_r", 1.0f);
    setRow(p, "fx.delay.feedback", 0.0f);
    setRow(p, "fx.delay.mix", 100.0f);
    CHECK_THAT(p.getTailLengthSeconds(), WithinAbs(1.0 + tailMarginSeconds, tolerance));

    PlayHead head;
    head.info.setBpm(60.0);
    p.setPlayHead(&head);
    p.prepareToPlay(48000.0, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    p.processBlock(buffer, midi);
    p.setPlayHead(nullptr);
    CHECK_THAT(p.getTailLengthSeconds(), WithinAbs(2.0 + tailMarginSeconds, tolerance));
}
