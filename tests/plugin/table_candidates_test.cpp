// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The parameter table prototype's own tests (M1.9 task 2, stage 1;
// docs/interop/parameter-table.md): the table covers the engine, each law is
// its definition, each text reads back, the menus' host values are stable,
// and the table on task 1's layer renders as the Synth given its outputs.

#include "table_candidates.hpp"
#include "table_processor.hpp"

#include "allocation_counter.hpp"
#include "render_script.hpp"

#include <anoesis/dsp/effects/compressor.hpp>
#include <anoesis/dsp/effects/eq.hpp>
#include <anoesis/dsp/filters/ladder_filter.hpp>
#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis/dsp/voice/voice.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace tb = anoesis::test::table;
namespace sc = anoesis::test::script;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using Catch::Matchers::WithinULP;

namespace
{

std::vector<tb::Settings> spread()
{
    return {
        tb::Settings{.synced = tb::SyncedKnobs::oneKnob},
        tb::Settings{.synced = tb::SyncedKnobs::twoRows},
        tb::Settings{.capacity = tb::Capacity::exact},
        tb::Settings{.synced = tb::SyncedKnobs::twoRows, .capacity = tb::Capacity::thirtyTwo},
    };
}

const tb::Row& rowNamed(const tb::Table& t, std::string_view id)
{
    for (const auto& r : t.rows)
    {
        if (r.id == id)
        {
            return r;
        }
    }
    FAIL_CHECK("no row " << id);
    return t.rows.front();
}

int rowIndex(const tb::Table& t, std::string_view id)
{
    return static_cast<int>(&rowNamed(t, id) - t.rows.data());
}

} // namespace

TEST_CASE("every engine input is one row's output or excluded, in every candidate", "[table]")
{
    for (const auto s : spread())
    {
        const auto& t = tb::tableFor(s);
        CHECK(tb::coverageErrors(t) == 0);
    }
}

TEST_CASE("the coverage check catches a missing, a doubled and an unread input", "[table]")
{
    const auto t = tb::tableFor({});
    auto missing = t;
    missing.outputs.pop_back();
    CHECK(tb::coverageErrors(missing) == 2); // the input, and the row only it read
    auto doubled = t;
    doubled.outputs.push_back(doubled.outputs.front());
    CHECK(tb::coverageErrors(doubled) == 1);
    auto unread = t;
    unread.rows.push_back(unread.rows.front());
    CHECK(tb::coverageErrors(unread) == 1);
    auto lawless = t;
    lawless.outputs.front().law = nullptr;
    CHECK(tb::coverageErrors(lawless) == 2); // the output, and the input it no longer reaches
}

TEST_CASE("the IDs are permanent IDs' form, unique, and the names unique", "[table]")
{
    for (const auto s : spread())
    {
        const auto& t = tb::tableFor(s);
        std::set<std::string> ids;
        std::set<std::string> names;
        for (const auto& r : t.rows)
        {
            CAPTURE(r.id);
            CHECK(anoesis::interop::isValidParameterId(r.id));
            CHECK(ids.insert(std::string{r.id}).second);
            CHECK(names.insert(std::string{r.name}).second);
        }
    }
}

TEST_CASE("every default is a legal value of its row", "[table]")
{
    for (const auto s : spread())
    {
        for (const auto& r : tb::tableFor(s).rows)
        {
            CAPTURE(r.id);
            CHECK(r.defaultValue >= r.minimum);
            CHECK(r.defaultValue <= r.maximum);
            CHECK_THAT(tb::rowValueOf(r, tb::normalisedOf(r, r.defaultValue)), WithinAbs(r.defaultValue, 1e-5));
        }
    }
}

TEST_CASE("the laws are their definitions", "[table]")
{
    namespace law = tb::law;
    namespace fx = anoesis::dsp::effects;
    CHECK_THAT(law::stageSeconds(0.0f, 0.0f), WithinULP(0.0f, 0));
    CHECK_THAT(law::stageSeconds(10.0f, 0.0f), WithinRel(25.0f, 1e-6f));
    CHECK_THAT(law::stageSeconds(5.0f, 0.0f), WithinRel(25.0f * std::pow(0.5f, 4.64f), 1e-6f)); // about 1 s
    CHECK_THAT(law::detune(10.0f, 2.0f), WithinRel(3.3219f, 1e-6f));
    CHECK_THAT(law::detune(10.0f, 8.0f), WithinRel(2.2f, 1e-5f));
    CHECK_THAT(law::detune(5.0f, 2.0f), WithinRel(3.3219f / 4.0f, 1e-6f));
    CHECK_THAT(law::driveGain(0.0f, 0.0f), WithinULP(1.0f, 0));
    CHECK_THAT(law::driveGain(10.0f, 0.0f), WithinRel(std::pow(10.0f, 1.2f), 1e-6f)); // +24 dB
    CHECK_THAT(law::mixInternal(10.0f, 0.0f), WithinULP(15.0f, 0));
    CHECK_THAT(law::delaySeconds(0.0f, 0.0f), WithinRel(0.001f, 1e-6f));
    CHECK_THAT(law::delaySeconds(1.0f, 0.0f), WithinRel(1.0f, 1e-6f));
    CHECK_THAT(law::arpMilliseconds(0.0f, 0.0f), WithinRel(2000.0f, 1e-6f));
    CHECK_THAT(law::arpMilliseconds(1.0f, 0.0f), WithinRel(31.25f, 1e-5f));
    CHECK_THAT(law::chorusHz(0.0f, 0.0f), WithinRel(0.01f, 1e-6f));
    CHECK_THAT(law::chorusHz(1.0f, 0.0f), WithinRel(27.5f, 1e-5f));
    // The library's laws are called, not copied.
    for (const float v : {0.0f, 0.3f, 0.77f, 1.0f})
    {
        CHECK_THAT(law::eqBassHz(v, 0.0f), WithinULP(fx::eqBassHzFor(v), 0));
        CHECK_THAT(law::ratio(v, 0.0f), WithinULP(fx::compressorRatioFor(v), 0));
        CHECK_THAT(law::attackSeconds(v, 0.0f), WithinULP(fx::compressorAttackSecondsFor(v), 0));
        CHECK_THAT(law::thresholdDb((v * 30.0f) - 30.0f, 0.0f), WithinAbs(fx::compressorThresholdDbFor(v), 1e-5));
    }
}

TEST_CASE("the menus reach the engine's enums in Sylenth1's order", "[table]")
{
    namespace law = tb::law;
    using anoesis::dsp::FilterInput;
    using anoesis::dsp::FilterResponse;
    using anoesis::dsp::Waveform;
    CHECK(static_cast<Waveform>(static_cast<int>(law::oscWave(0.0f, 0.0f))) == Waveform::sine);
    CHECK(static_cast<Waveform>(static_cast<int>(law::oscWave(1.0f, 0.0f))) == Waveform::saw);
    CHECK(static_cast<Waveform>(static_cast<int>(law::oscWave(7.0f, 0.0f))) == Waveform::noise);
    // Past the real entries (a capacity's spare): the last.
    CHECK(static_cast<Waveform>(static_cast<int>(law::oscWave(15.0f, 0.0f))) == Waveform::noise);
    CHECK(static_cast<FilterInput>(static_cast<int>(law::filterInput(0.0f, 0.0f))) == FilterInput::own);
    CHECK(static_cast<FilterInput>(static_cast<int>(law::filterInput(2.0f, 0.0f))) == FilterInput::none);
    CHECK(law::filterBypass(0.0f, 1.0f) > 0.5f);
    CHECK(law::filterBypass(1.0f, 1.0f) < 0.5f);
    CHECK(static_cast<FilterResponse>(static_cast<int>(law::filterResponse(1.0f, 1.0f))) == FilterResponse::lp24);
    CHECK(static_cast<FilterResponse>(static_cast<int>(law::filterResponse(2.0f, 0.0f))) == FilterResponse::bp12);
    CHECK(static_cast<FilterResponse>(static_cast<int>(law::filterResponse(13.0f, 0.0f))) == FilterResponse::hp12);
    CHECK(law::portamentoMode(0.0f, 0.0f) > 0.5f); // Slide
    CHECK_THAT(law::arpMode(15.0f, 0.0f), WithinULP(9.0f, 0));
    CHECK_THAT(law::lfoSyncIndex(0.0f, 0.0f), WithinULP(0.0f, 0));
    CHECK_THAT(law::lfoSyncIndex(1.0f, 0.0f), WithinULP(29.0f, 0));
    CHECK(tb::noteLabel(anoesis::dsp::syncNoteValues[static_cast<std::size_t>(law::arpSyncIndex(0.0f, 0.0f))]) ==
          "1/1");
    CHECK(tb::noteLabel(anoesis::dsp::syncNoteValues[static_cast<std::size_t>(law::arpSyncIndex(1.0f, 0.0f))]) ==
          "1/64");
    CHECK(tb::noteLabel(tb::noteOf(tb::NoteList::delay, 0)) == "1/64");
    CHECK(tb::noteLabel(tb::noteOf(tb::NoteList::delay, 15)) == "1/2");
}

TEST_CASE("a menu's stored values decode to their entries under both mappings", "[table]")
{
    // The template stores entry k at k/(n-1) (the waveforms at k/7, the
    // destinations at k/32).
    for (int n = 2; n <= 33; ++n)
    {
        for (int k = 0; k < n; ++k)
        {
            const float v = tb::choiceValue(k, n);
            CHECK(tb::choiceEntry(v, n, tb::ChoiceMapping::rounded) == k);
            CHECK(tb::choiceEntry(v, n, tb::ChoiceMapping::bands) == k);
        }
    }
    // Between them they differ from three entries up.
    CHECK(tb::choiceEntry(0.3f, 3, tb::ChoiceMapping::rounded) == 1);
    CHECK(tb::choiceEntry(0.3f, 3, tb::ChoiceMapping::bands) == 0);
    CHECK(tb::choiceEntry(0.3f, 2, tb::ChoiceMapping::rounded) == tb::choiceEntry(0.3f, 2, tb::ChoiceMapping::bands));
}

TEST_CASE("rounded is the binding's own reading of a choice", "[table]")
{
    const auto& t = tb::tableFor({});
    const auto& wave = rowNamed(t, "osc.a1.wave");
    for (int i = 0; i <= 1000; ++i)
    {
        const float v = static_cast<float>(i) / 1000.0f;
        CHECK(static_cast<int>(tb::rowValueOf(wave, v)) == tb::choiceEntry(v, wave.steps, tb::ChoiceMapping::rounded));
    }
}

TEST_CASE("with a capacity, an appended entry moves no host value", "[table]")
{
    const auto cap = tb::capacityOf(tb::Capacity::sixteen, 8);
    const auto capAfter = tb::capacityOf(tb::Capacity::sixteen, 9);
    const auto exact = tb::capacityOf(tb::Capacity::exact, 8);
    const auto exactAfter = tb::capacityOf(tb::Capacity::exact, 9);
    int moved = 0;
    int movedExact = 0;
    for (int k = 0; k < 8; ++k)
    {
        moved += std::bit_cast<std::uint32_t>(tb::choiceValue(k, cap)) ==
                         std::bit_cast<std::uint32_t>(tb::choiceValue(k, capAfter))
                     ? 0
                     : 1;
        movedExact += std::bit_cast<std::uint32_t>(tb::choiceValue(k, exact)) ==
                              std::bit_cast<std::uint32_t>(tb::choiceValue(k, exactAfter))
                          ? 0
                          : 1;
    }
    CHECK(moved == 0);
    CHECK(movedExact == 7); // all but the first
    // A spare entry shows and plays the last real one.
    const auto& wave = rowNamed(tb::tableFor({}), "osc.a1.wave");
    CHECK(wave.steps == 16);
    CHECK(tb::toText(wave, 12.0f, false) == "Noise");
}

TEST_CASE("every row's text reads back to its value", "[table]")
{
    for (const auto s : spread())
    {
        const auto& t = tb::tableFor(s);
        for (const auto& r : t.rows)
        {
            for (const bool sync : {false, true})
            {
                for (int i = 0; i <= 200; ++i)
                {
                    const float v = static_cast<float>(i) / 200.0f;
                    const float value = tb::rowValueOf(r, v);
                    const auto text = tb::toText(r, value, sync);
                    const auto back = tb::fromText(r, text, sync);
                    CAPTURE(r.id, sync, v, text);
                    REQUIRE(back.has_value());
                    const float again = tb::rowValueOf(r, tb::normalisedOf(r, back.value_or(0.0f)));
                    if (r.kind == tb::Kind::continuous && r.text != tb::Text::lfoRate &&
                        r.text != tb::Text::delayTime && r.text != tb::Text::arpTime)
                    {
                        // Two decimals of the shown unit: within a host step of 0.4 %.
                        CHECK(std::abs(tb::normalisedOf(r, again) - v) < 0.004f);
                    }
                    else if (r.kind != tb::Kind::continuous)
                    {
                        CHECK(tb::toText(r, again, sync) == text);
                    }
                    else
                    {
                        // A synced one-knob row reads back to the same text.
                        CHECK(tb::toText(r, again, sync) == text);
                    }
                }
            }
        }
    }
}

TEST_CASE("an output is sent only when its value changes", "[table]")
{
    tb::TableProcessor p;
    const auto& t = p.table();
    p.setRateAndBufferSizeDetails(sc::rate, 64);
    p.prepareToPlay(sc::rate, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    const auto set = [&](std::string_view id, float value)
    {
        const auto& r = rowNamed(t, id);
        p.parameter(static_cast<std::size_t>(rowIndex(t, id))).setValueNotifyingHost(tb::normalisedOf(r, value));
        p.processBlock(buffer, midi);
        return p.lastEvents();
    };
    CHECK(set("osc.a1.volume", 10.0f) == 0); // its default
    CHECK(set("osc.a1.volume", 5.0f) == 1);
    CHECK(set("osc.a1.voices", 4.0f) == 1); // Detune 0 at any count
    CHECK(set("osc.a1.detune", 5.0f) == 1);
    CHECK(set("osc.a1.voices", 8.0f) == 2); // the count and the Detune it scales
    CHECK(set("tempo.sync", 1.0f) == 3);
    CHECK(set("filter.a.slope", 0.0f) == 1); // the response; not the bypass
    CHECK(set("filter.a.type", 3.0f) == 1);  // Highpass: the response
    CHECK(set("filter.a.type", 0.0f) == 2);  // Bypass: the bypass, and the response back to a lowpass
}

TEST_CASE("the table on the binding renders as the Synth given its outputs, at any host block", "[table]")
{
    const auto s = spread().at(GENERATE(0U, 1U, 2U, 3U));
    const int block = GENERATE(1, 37, 4096);
    CAPTURE(static_cast<int>(s.synced), static_cast<int>(s.capacity), block);
    const auto script = tb::tableScript(tb::tableFor(s));
    tb::TableProcessor p{s};
    const auto out = sc::render(p, script, block, block);
    const auto reference = tb::renderReference(s, script, block);
    CHECK(sc::peak(out) > 0.01f);
    CHECK(sc::differing(out, reference) == 0);
}

TEST_CASE("processBlock allocates nothing with every row changed", "[table]")
{
    tb::TableProcessor p;
    p.setRateAndBufferSizeDetails(sc::rate, 512);
    p.prepareToPlay(sc::rate, 512);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    midi.ensureSize(1024);
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
    p.processBlock(buffer, midi);
    for (std::size_t r = 0; r < p.table().rows.size(); ++r)
    {
        p.parameter(r).setValueNotifyingHost(0.37f);
    }
    std::size_t allocations = 0;
    {
        const anoesis::test::AllocationCounter counter;
        p.processBlock(buffer, midi);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(p.lastEvents() > 150);
}
