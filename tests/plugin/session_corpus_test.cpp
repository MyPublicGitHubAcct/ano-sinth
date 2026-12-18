// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// The session corpus (M1.10 task 2, stage 2; docs/interop/banks.md#as-built):
// sessions of every session version in tests/golden/sessions/version-<n>/,
// each with what a restore must give: the report, every row's host value to
// the bit, every menu, the interface state, the settings, the locks and the
// seed. A project saved by any build reopens the same in every later one. A
// session and its expectation are written once, by the build of their
// version, through the hidden [.session-corpus-write] test, which writes
// only what is missing: never regenerated, never edited.

#include "locking.hpp"
#include "parameter_table.hpp"
#include "plugin_processor.hpp"
#include "preset_layout.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis/test/uniform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <string_view>

namespace
{

namespace io = anoesis::interop;
namespace mod = anoesis::dsp::modulation;
namespace fs = std::filesystem;

/// A version's cases, by name. A case is never removed or renamed.
struct Version
{
    int version;
    std::span<const std::string_view> cases;
};

constexpr std::array<std::string_view, 2> versionOneCases{"init", "edited"};
/// Version 2 (M1.10 task 2): the patch as a preset, a row left between its
/// steps exactly ("edited"), the program and the slots changed.
constexpr std::array<std::string_view, 3> versionTwoCases{"init", "edited", "programs"};
/// This build's version and its cases: what the writer writes.
constexpr auto thisVersion = brutalis::session::version;
constexpr std::span<const std::string_view> thisVersionCases{versionTwoCases};

fs::path folderOf(int version)
{
    return anoesis::test::defaultGoldenDirectory() / "sessions" / ("version-" + std::to_string(version));
}

std::optional<std::string> readFile(const fs::path& path)
{
    std::ifstream in{path, std::ios::binary};
    if (!in.good())
    {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

std::string hexOf(float v)
{
    std::ostringstream s;
    s << std::hex << std::setw(8) << std::setfill('0') << std::bit_cast<std::uint32_t>(v);
    return s.str();
}

brutalis::PluginProcessor::Options seeded(std::uint64_t seed)
{
    return {.seed = seed, .settings = brutalis::InstanceSettings{}};
}

constexpr int block = 64;

void run(brutalis::PluginProcessor& p)
{
    juce::AudioBuffer<float> buffer{2, block};
    juce::MidiBuffer midi;
    p.processBlock(buffer, midi);
}

std::size_t rowOf(std::string_view id)
{
    const auto& rows = brutalis::parameterTable().rows;
    const auto it = std::ranges::find(rows, id, &brutalis::Row::id);
    REQUIRE(it != rows.end());
    return static_cast<std::size_t>(it - rows.begin());
}

/// The case's instance, as its build saved it.
void build(std::string_view name, brutalis::PluginProcessor& p)
{
    if (name == "init")
    {
        return;
    }
    if (name == "programs")
    {
        // Slot 6 edited and left (kept in its slot), slot 10 renamed, slot 8
        // playing with an edit of its own.
        const auto cutoff = rowOf("filter.a.cutoff");
        const auto resonance = rowOf("filter.a.resonance");
        p.setRateAndBufferSizeDetails(48000.0, block);
        p.prepareToPlay(48000.0, block);
        REQUIRE(p.selectProgram(5));
        run(p);
        p.parameter(cutoff).setValueNotifyingHost(0.25f);
        run(p);
        REQUIRE(p.selectProgram(7));
        run(p);
        REQUIRE(p.renameProgram(9, "Renamed"));
        p.parameter(resonance).setValueNotifyingHost(0.75f);
        run(p);
        return;
    }
    // "edited": every row moved, menus, the link, the interface, the
    // settings and locks.
    std::mt19937_64 random{20261208}; // NOLINT(bugprone-random-generator-seed): repeatable
    const anoesis::test::UniformReal<float> unit{.a = 0.0f, .b = 1.0f};
    for (std::size_t r = 0; r < brutalis::parameterTable().rows.size(); ++r)
    {
        p.parameter(r).setValueNotifyingHost(unit(random));
    }
    p.setDestination(3, mod::Destination::cutoffAB);
    p.setDestination(12, mod::Destination::pitchA);
    p.setMiscSource(1, mod::Source::velocity);
    p.setAmpLink(true);
    p.setSolo(true);
    p.selectPart(1);
    p.showStepPage(1);
    p.setSettings(brutalis::InstanceSettings{.masterTuneHz = 432.0f, .driftCents = 0.75f, .realtime = 1, .render = 8});
    auto locks = p.locks();
    (void)locks.setText("filter.a.cutoff part.b");
    p.setLocks(locks);
}

/// What a restore gave, as text: the report, then each row's host value as
/// its float's bits, each menu's key, the interface, the settings, the locks
/// and the seed.
std::string restoredText(int version, std::string_view name, const brutalis::PluginProcessor& p)
{
    const auto& layout = brutalis::presets::layout();
    const auto patch = p.patch();
    const auto s = p.settings();
    std::ostringstream out;
    out << "# What tests/golden/sessions/version-" << version << "/" << name << ".session restores to\n"
        << "# (M1.10 task 2): the report, each row's host value as its float's bits, each\n"
        << "# menu's key, the interface, the settings, the locks and the seed.\n"
        << "# Written once; never regenerated or edited.\n";
    out << "report unknown=" << p.lastLoad().unknown << " missing=" << p.lastLoad().missing << "\n";
    for (std::size_t r = 0; r < layout.rows.size(); ++r)
    {
        out << "row " << layout.rows[r].id << " " << hexOf(patch.rows[r]) << "\n";
    }
    for (std::size_t c = 0; c < layout.cells.size(); ++c)
    {
        out << "cell " << layout.cells[c].name << " " << layout.cells[c].keys[static_cast<std::size_t>(patch.cells[c])]
            << "\n";
    }
    out << "interface solo=" << (p.solo() ? 1 : 0) << " part=" << p.selectedPart() << " page=" << p.stepPage() << "\n";
    out << "settings tune=" << hexOf(s.masterTuneHz) << " drift=" << hexOf(s.driftCents) << " realtime=" << s.realtime
        << " render=" << s.render << "\n";
    out << "locks " << p.locks().text() << "\n";
    out << "seed " << std::hex << p.seed() << std::dec << "\n";
    if (version >= 2)
    {
        // The program, the bank's file and every slot that isn't the init
        // preset: its name and rows.
        const auto bank = p.bank();
        const auto init = io::initPreset(layout);
        out << "program " << (p.currentProgram() + 1) << "\n";
        out << "bank_file " << p.bankFile().getFullPathName().toStdString()
            << " found=" << (p.lastBankLoad().found ? 1 : 0) << " error=" << p.lastBankLoad().error << "\n";
        out << "bank name=" << bank.name << "\n";
        for (std::size_t slot = 0; slot < bank.presets.size(); ++slot)
        {
            if (io::samePreset(bank.presets[slot], init))
            {
                continue;
            }
            out << "slot " << (slot + 1) << " " << bank.presets[slot].meta.name << "\nslot_rows";
            for (const auto v : bank.presets[slot].patch.rows)
            {
                out << " " << hexOf(v);
            }
            out << "\n";
        }
    }
    return out.str();
}

std::string restoredFrom(int version, std::string_view name, const std::string& session)
{
    // Another seed than the saved one's, so the restore's seed shows.
    brutalis::PluginProcessor p{seeded(1)};
    p.setStateInformation(session.data(), static_cast<int>(session.size()));
    return restoredText(version, name, p);
}

} // namespace

TEST_CASE("Session corpus: every session of every version restores as its build saved it, to the bit",
          "[plugin][state][session-corpus]")
{
    for (const auto& [version, cases] :
         {Version{.version = 1, .cases = versionOneCases}, Version{.version = 2, .cases = versionTwoCases}})
    {
        CAPTURE(version);
        const auto folder = folderOf(version);
        std::size_t files = 0;
        for (const auto& entry : fs::directory_iterator{folder})
        {
            files += entry.path().extension() == ".session" ? 1U : 0U;
        }
        // A case is never removed; a new one is added to its version's list.
        CHECK(files == cases.size());
        for (const auto name : cases)
        {
            CAPTURE(name);
            const auto session = readFile(folder / (std::string{name} + ".session"));
            const auto expected = readFile(folder / (std::string{name} + ".expected"));
            REQUIRE(session.has_value());
            REQUIRE(expected.has_value());
            CHECK(restoredFrom(version, name, session.value_or("")) == expected.value_or(""));
        }
    }
}

TEST_CASE("Session corpus: writes this build's sessions that are missing, never one that exists",
          "[.][session-corpus-write]")
{
    // Only this build's version: an older version's files come from its own
    // build.
    const auto version = thisVersion;
    const auto folder = folderOf(version);
    fs::create_directories(folder);
    for (const auto name : thisVersionCases)
    {
        CAPTURE(name);
        const auto file = folder / (std::string{name} + ".session");
        const auto expectation = folder / (std::string{name} + ".expected");
        if (fs::exists(file) || fs::exists(expectation))
        {
            continue;
        }
        std::string session;
        std::string held;
        {
            brutalis::PluginProcessor p{seeded(0x5e55'1000 + name.size())};
            build(name, p);
            juce::MemoryBlock data;
            p.getStateInformation(data);
            session.assign(static_cast<const char*>(data.getData()), data.getSize());
            held = restoredText(version, name, p);
        }
        // The restore gives what the instance held: every row, menu and
        // setting, its locks and its seed (the instance gone, so its seed is
        // free to take).
        const auto written = restoredFrom(version, name, session);
        REQUIRE(written == held);
        std::ofstream{file, std::ios::binary} << session;
        std::ofstream{expectation, std::ios::binary} << written;
    }
}
