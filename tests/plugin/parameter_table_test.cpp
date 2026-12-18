// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The parameter table as decided (M1.9 task 2, stage 2;
// docs/interop/parameter-table.md#as-built): the stage-1 prototype at the
// decided settings (one knob per synced control, the rounded mapping, a
// capacity of 16), row for row and law for law; its coverage; the text a host
// sees, which reads Sync and Free; the menus' capacity; the init patch; an
// output sent only when its value changes; and the plugin rendering as the
// prototype's processor, to the bit.

#include "earlier_settings.hpp"
#include "parameter_table.hpp"
#include "parameter_text.hpp"
#include "plugin_processor.hpp"
#include "table_candidates.hpp"
#include "table_processor.hpp"

#include "binding_candidates.hpp"
#include "render_script.hpp"

#include <anoesis/dsp/oscillators/waveform.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tb = anoesis::test::table;
namespace sc = anoesis::test::script;
namespace io = anoesis::interop;
using anoesis::test::binding::same;
using Catch::Matchers::WithinAbs;

namespace
{

const brutalis::Table& table()
{
    return brutalis::parameterTable();
}

std::size_t rowOf(std::string_view id)
{
    const auto r = brutalis::rowIndex(id);
    REQUIRE(r.has_value());
    return r.value_or(0);
}

const brutalis::Row& row(std::string_view id)
{
    return table().rows[rowOf(id)];
}

/// Every row's value, for the text functions: the defaults, then whatever a
/// test sets.
struct Values final : io::RowValues
{
    std::vector<float> v;

    Values()
    {
        for (const auto& r : table().rows)
        {
            v.push_back(r.defaultValue);
        }
    }
    [[nodiscard]] float rowValue(std::size_t r) const noexcept override
    {
        return v[r];
    }
};

/// A row's legal values at 21 host values from 0 to 1.
std::vector<float> valuesOf(const brutalis::Row& r)
{
    std::vector<float> out;
    for (int i = 0; i <= 20; ++i)
    {
        out.push_back(brutalis::rowValueOf(r, static_cast<float>(i) / 20.0f));
    }
    return out;
}

/// Both run with denormals flushed, as the plugin's processBlock() does.
template <typename P>
std::vector<float> renderFlushed(P& p, const sc::Script& s, int block)
{
    const juce::ScopedNoDenormals noDenormals;
    return sc::render(p, s, block, block);
}

} // namespace

TEST_CASE("the table is the prototype's at the decided settings, row for row and law for law", "[plugin][table]")
{
    const auto& t = table();
    const auto& p = tb::tableFor({});
    CHECK(t.rows.size() == 220);
    CHECK(t.outputs.size() == 227);
    REQUIRE(t.rows.size() == p.rows.size());
    REQUIRE(t.outputs.size() == p.outputs.size());
    for (std::size_t r = 0; r < t.rows.size(); ++r)
    {
        const auto& a = t.rows[r];
        const auto& b = p.rows[r];
        CAPTURE(a.id);
        CHECK(a.id == b.id);
        CHECK(a.name == b.name);
        CHECK(static_cast<int>(a.kind) == static_cast<int>(b.kind));
        CHECK(same(a.minimum, b.minimum));
        CHECK(same(a.maximum, b.maximum));
        CHECK(same(a.defaultValue, b.defaultValue));
        CHECK(a.steps == b.steps);
        CHECK(static_cast<int>(a.group) == static_cast<int>(b.group));
        CHECK(static_cast<int>(a.text) == static_cast<int>(b.text));
        CHECK(static_cast<int>(a.notes) == static_cast<int>(b.notes));
        CHECK(a.placeholder == b.placeholder);
        REQUIRE(a.labels.size() == b.labels.size());
        for (std::size_t k = 0; k < a.labels.size(); ++k)
        {
            CHECK(a.labels[k] == b.labels[k]);
        }
        REQUIRE((a.shown == nullptr) == (b.shown == nullptr));
        if (a.shown != nullptr && b.shown != nullptr)
        {
            for (const float v : valuesOf(a))
            {
                CHECK(same(a.shown(v, 0.0f), b.shown(v, 0.0f)));
            }
        }
    }
    for (std::size_t i = 0; i < t.outputs.size(); ++i)
    {
        const auto& a = t.outputs[i];
        const auto& b = p.outputs[i];
        CAPTURE(i, t.rows[static_cast<std::size_t>(a.a)].id);
        CHECK(a.param == b.param);
        CHECK(a.index == b.index);
        CHECK(a.a == b.a);
        CHECK(a.b == b.b);
        const auto second = a.b >= 0 ? valuesOf(t.rows[static_cast<std::size_t>(a.b)]) : std::vector<float>{0.0f};
        for (const float va : valuesOf(t.rows[static_cast<std::size_t>(a.a)]))
        {
            for (const float vb : second)
            {
                CHECK(same(a.law(va, vb), b.law(va, vb)));
            }
        }
    }
}

TEST_CASE("every engine input is one row's output or excluded, and the check catches each fault", "[plugin][table]")
{
    CHECK(brutalis::coverageErrors(table()) == 0);
    auto missing = table();
    missing.outputs.pop_back();
    CHECK(brutalis::coverageErrors(missing) == 2); // the input, and the row only it read
    auto doubled = table();
    doubled.outputs.push_back(doubled.outputs.front());
    CHECK(brutalis::coverageErrors(doubled) == 1);
    auto unread = table();
    unread.rows.push_back(unread.rows.front());
    CHECK(brutalis::coverageErrors(unread) == 1);
    // Checked only at run time (coverageErrors() says why).
    auto lawless = table();
    lawless.outputs.front().law = nullptr;
    CHECK(brutalis::coverageErrors(lawless) == 2); // the output, and the input it no longer reaches
}

TEST_CASE("the IDs are permanent IDs' form and unique, the names unique, the defaults legal", "[plugin][table]")
{
    std::set<std::string> ids;
    std::set<std::string> names;
    for (const auto& r : table().rows)
    {
        CAPTURE(r.id);
        CHECK(io::isValidParameterId(r.id));
        CHECK(ids.insert(std::string{r.id}).second);
        CHECK(names.insert(std::string{r.name}).second);
        CHECK(r.defaultValue >= r.minimum);
        CHECK(r.defaultValue <= r.maximum);
        CHECK_THAT(brutalis::rowValueOf(r, brutalis::normalisedOf(r, r.defaultValue)), WithinAbs(r.defaultValue, 1e-5));
        CHECK(brutalis::rowIndex(r.id) == static_cast<std::size_t>(&r - table().rows.data()));
    }
    CHECK_FALSE(brutalis::rowIndex("osc.a3.wave").has_value());
}

TEST_CASE("the extensible menus have 16 host steps; a spare entry plays and shows the last", "[plugin][table]")
{
    const std::set<std::string_view> extensible{
        "osc.a1.wave", "osc.a2.wave",   "osc.b1.wave",   "osc.b2.wave", "lfo.1.wave",
        "lfo.2.wave",  "filter.a.type", "filter.b.type", "arp.mode",    "fx.distortion.type",
    };
    std::size_t found = 0;
    for (const auto& r : table().rows)
    {
        if (r.kind != brutalis::Kind::choice || r.labels.empty())
        {
            continue;
        }
        CAPTURE(r.id);
        if (extensible.contains(r.id))
        {
            ++found;
            CHECK(r.steps == brutalis::extensibleMenuSteps);
        }
        else
        {
            CHECK(std::cmp_equal(r.steps, r.labels.size()));
        }
    }
    CHECK(found == extensible.size());
    // Entry k is stored at k/15, whatever Phase 2 appends.
    const auto& wave = row("osc.a1.wave");
    CHECK(same(brutalis::normalisedOf(wave, 1.0f), 1.0f / 15.0f));
    CHECK(brutalis::toText(wave, 12.0f, false) == "Noise");
    using anoesis::dsp::Waveform;
    CHECK(static_cast<Waveform>(static_cast<int>(brutalis::law::oscWave(15.0f, 0.0f))) == Waveform::noise);
}

TEST_CASE("every row's text reads back to its value, with Sync off and on", "[plugin][table]")
{
    for (const auto& r : table().rows)
    {
        for (const bool note : {false, true})
        {
            for (int i = 0; i <= 200; ++i)
            {
                const float v = static_cast<float>(i) / 200.0f;
                const float value = brutalis::rowValueOf(r, v);
                const auto text = brutalis::toText(r, value, note);
                const auto back = brutalis::fromText(r, text, note);
                CAPTURE(r.id, note, v, text);
                REQUIRE(back.has_value());
                const float again = brutalis::rowValueOf(r, brutalis::normalisedOf(r, back.value_or(0.0f)));
                if (r.kind == brutalis::Kind::continuous && r.notes == brutalis::NoteList::none)
                {
                    // Two decimals of the shown unit, or four significant
                    // digits of a law's: within 0.4 % of the travel.
                    CHECK(std::abs(brutalis::normalisedOf(r, again) - v) < 0.004f);
                }
                else
                {
                    CHECK(brutalis::toText(r, again, note) == text);
                }
            }
        }
    }
}

TEST_CASE("a synced knob shows its note value with Sync on, unless its LFO is free", "[plugin][table]")
{
    Values values;
    const auto& t = table();
    const auto& rate = row("lfo.1.rate");
    CHECK_FALSE(brutalis::showsNote(t, rate, values));
    values.v[rowOf("tempo.sync")] = 1.0f;
    CHECK(brutalis::showsNote(t, rate, values));
    CHECK(brutalis::showsNote(t, row("arp.time"), values));
    CHECK(brutalis::showsNote(t, row("fx.delay.time_r"), values));
    CHECK_FALSE(brutalis::showsNote(t, row("fx.chorus.rate"), values));
    // A free LFO ignores Sync (manual p. 20), as the engine does.
    values.v[rowOf("lfo.1.free")] = 1.0f;
    CHECK_FALSE(brutalis::showsNote(t, rate, values));
    CHECK(brutalis::showsNote(t, row("lfo.2.rate"), values));
}

TEST_CASE("a host sees each row's text, which follows Sync and Free", "[plugin][table]")
{
    const brutalis::PluginProcessor plugin{{.seed = 1, .settings = anoesis::test::earlierSettings()}};
    const auto text = [&](std::string_view id, float normalised)
    {
        return plugin.parameter(rowOf(id)).getText(normalised, 0).toStdString();
    };
    CHECK(text("lfo.1.rate", 0.5f) == "3.162 Hz");
    CHECK(text("arp.time", 0.5f) == "250.0 ms");
    CHECK(text("fx.delay.time_l", 0.5f) == "31.62 ms");
    CHECK(text("fx.comp.ratio", 0.5f) == "1.980:1");
    CHECK(text("osc.a1.wave", 1.0f) == "Noise");
    CHECK(text("arp.wrap", 0.0f) == "-");
    CHECK(text("osc.a1.octave", 1.0f) == "+3");

    plugin.parameter(rowOf("tempo.sync")).setValueNotifyingHost(1.0f);
    CHECK(text("lfo.1.rate", 0.5f) == "1/2T");
    CHECK(text("arp.time", 0.5f) == "1/8");
    CHECK(text("fx.delay.time_l", 0.5f) == "1/16D");
    auto& rate = plugin.parameter(rowOf("lfo.1.rate"));
    CHECK(rate.getText(rate.getValueForText("1/4"), 0) == "1/4");
    plugin.parameter(rowOf("lfo.1.free")).setValueNotifyingHost(1.0f);
    CHECK(text("lfo.1.rate", 0.5f) == "3.162 Hz");
    CHECK_THAT(rate.getValueForText("3.162 Hz"), WithinAbs(0.5, 1e-4));
    // Text the row can't read leaves its value as it is.
    rate.setValueNotifyingHost(0.25f);
    CHECK_THAT(rate.getValueForText("fast"), WithinAbs(0.25, 0.0));
}

TEST_CASE("the engine starts at the init patch, the table's defaults", "[plugin][table]")
{
    const brutalis::PluginProcessor plugin{{.seed = 1, .settings = anoesis::test::earlierSettings()}};
    const auto& t = table();
    std::vector<float> defaults;
    for (std::size_t r = 0; r < t.rows.size(); ++r)
    {
        defaults.push_back(t.rows[r].defaultValue);
        CHECK(same(plugin.receivedValue(r), t.rows[r].defaultValue));
    }
    for (std::size_t i = 0; i < t.outputs.size(); ++i)
    {
        CAPTURE(i);
        CHECK(same(plugin.sentOutput(i), brutalis::outputValue(t.outputs[i], defaults)));
    }
    // V9: A1 a Saw at one voice, the other oscillators at none.
    CHECK(same(plugin.receivedValue(rowOf("osc.a1.voices")), 1.0f));
    CHECK(same(plugin.receivedValue(rowOf("osc.b2.voices")), 0.0f));
}

TEST_CASE("an output is sent only when its value changes", "[plugin][table]")
{
    brutalis::PluginProcessor plugin{{.seed = 1, .settings = anoesis::test::earlierSettings()}};
    plugin.setRateAndBufferSizeDetails(sc::rate, 64);
    plugin.prepareToPlay(sc::rate, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    const auto set = [&](std::string_view id, float value)
    {
        plugin.parameter(rowOf(id)).setValueNotifyingHost(brutalis::normalisedOf(row(id), value));
        plugin.processBlock(buffer, midi);
        return plugin.parameterEvents();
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
    CHECK(set("lfo.1.rate", 0.75f) == 2);    // its free value and its note value
    plugin.processBlock(buffer, midi);
    CHECK(plugin.parameterEvents() == 0);
}

TEST_CASE("the plugin renders as the prototype's processor, to the bit, at any host block", "[plugin][table]")
{
    const int block = GENERATE(1, 37, 4096);
    CAPTURE(block);
    const auto script = tb::tableScript(tb::tableFor({}));
    brutalis::PluginProcessor plugin{{.seed = 1, .settings = anoesis::test::earlierSettings()}};
    tb::TableProcessor prototype;
    const auto out = renderFlushed(plugin, script, block);
    CHECK(sc::peak(out) > 0.01f);
    CHECK(sc::differing(out, renderFlushed(prototype, script, block)) == 0);
}
