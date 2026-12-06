// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

// Host parameter IDs are permanent (M1.9 task 1, stage 2;
// docs/interop/parameters.md#as-built; the full table from task 2,
// docs/interop/parameter-table.md#as-built): the table's IDs and version hints are
// checked against the tracked list tests/golden/parameters/ids.txt. A row
// removed or renamed, or a version hint changed, fails; a new row is appended
// to the list in the same change. The list is edited by hand, never
// regenerated.

#include "parameter_table.hpp"
#include "plugin_processor.hpp"

#include <anoesis/test/golden.hpp>
#include <anoesis_interop/anoesis_interop.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace
{

/// The list: ID to version hint, in its order. Blank lines and lines starting
/// with '#' are skipped.
std::map<std::string, int> readList(std::size_t& lines, std::set<std::string>& duplicates)
{
    std::ifstream file{anoesis::test::defaultGoldenDirectory() / "parameters" / "ids.txt"};
    REQUIRE(file.good());
    std::map<std::string, int> ids;
    std::string line;
    lines = 0;
    while (std::getline(file, line))
    {
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        std::istringstream fields{line};
        std::string id;
        int hint = 0;
        fields >> id >> hint;
        ++lines;
        if (!ids.emplace(id, hint).second)
        {
            duplicates.insert(id);
        }
    }
    return ids;
}

} // namespace

TEST_CASE("every parameter ID is in the tracked list, with its version hint", "[plugin][parameters]")
{
    std::size_t lines = 0;
    std::set<std::string> duplicates;
    const auto list = readList(lines, duplicates);
    CHECK(duplicates.empty());

    std::set<std::string> inTable;
    for (const auto& spec : brutalis::parameterSpecs())
    {
        const auto& id = spec.id;
        CAPTURE(id);
        CHECK(anoesis::interop::isValidParameterId(id));
        CHECK(inTable.insert(id).second); // no ID twice
        CHECK(spec.versionHint >= 1);
        const auto entry = list.find(id);
        // A new row: append "<id> <hint>" to tests/golden/parameters/ids.txt.
        CHECK(entry != list.end());
        if (entry != list.end())
        {
            CHECK(entry->second == spec.versionHint);
        }
    }
    for (const auto& [id, hint] : list)
    {
        CAPTURE(id);
        // Removed or renamed: IDs are permanent once released.
        CHECK(inTable.contains(id));
    }
}

TEST_CASE("the processor shows the host every row, with its ID", "[plugin][parameters]")
{
    const brutalis::PluginProcessor processor;
    const auto specs = brutalis::parameterSpecs();
    const auto& parameters = processor.getParameters();
    REQUIRE(static_cast<std::size_t>(parameters.size()) == specs.size());
    for (std::size_t r = 0; r < specs.size(); ++r)
    {
        const auto* p = dynamic_cast<const juce::HostedAudioProcessorParameter*>(parameters[static_cast<int>(r)]);
        REQUIRE(p != nullptr);
        CHECK(p->getParameterID().toStdString() == specs[r].id);
        CHECK(p->getVersionHint() == specs[r].versionHint);
        CHECK(p->isAutomatable());
    }
}
