// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "session_layout.hpp"

#include <array>
#include <charconv>
#include <system_error>

namespace brutalis
{

namespace mod = anoesis::dsp::modulation;

std::vector<float> initialCells(const InstanceSettings& settings)
{
    const auto s = sanitised(settings);
    std::vector<float> v(cellCount, 0.0f);
    v[cellIndex(Cell::masterTune)] = s.masterTuneHz;
    v[cellIndex(Cell::drift)] = s.driftCents;
    v[cellIndex(Cell::realtime)] = static_cast<float>(s.realtime);
    v[cellIndex(Cell::render)] = static_cast<float>(s.render);
    v[cellIndex(Cell::scale)] = 1.0f;
    for (std::size_t slot = 0; slot < destinationMenus; ++slot)
    {
        v[cellIndex(Cell::destination, slot)] = static_cast<float>(mod::Destination::none);
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        v[cellIndex(Cell::miscSource, m)] = static_cast<float>(mod::Source::none);
    }
    return v;
}

namespace session
{

namespace
{

/// The slots' owners in pairs, as the table names them (mod.lfo_1.amount_1).
constexpr std::array<std::string_view, 8> slotPairs{
    "mod_env_1", "mod_env_2", "lfo_1", "lfo_2", "misc_1a", "misc_1b", "misc_2a", "misc_2b",
};

} // namespace

std::string destinationName(std::size_t slot)
{
    return "mod." + std::string{slotPairs[slot / 2]} + ".destination_" + std::to_string((slot % 2) + 1);
}

std::string miscSourceName(std::size_t misc)
{
    return "mod." + std::string{slotPairs[(firstMiscSlot / 2) + misc]} + ".source";
}

std::vector<std::pair<std::string, std::string>> names()
{
    std::vector<std::pair<std::string, std::string>> all;
    all.emplace_back(engineSection, seedName);
    for (std::size_t slot = 0; slot < destinationMenus; ++slot)
    {
        all.emplace_back(menusSection, destinationName(slot));
    }
    for (std::size_t m = 0; m < miscMenus; ++m)
    {
        all.emplace_back(menusSection, miscSourceName(m));
    }
    all.emplace_back(menusSection, linkName);
    for (const auto n : {soloName, partName, pageName, keyboardName, scaleName, deckPageName})
    {
        all.emplace_back(interfaceSection, n);
    }
    for (const auto n : {tuneName, driftName, realtimeName, renderName})
    {
        all.emplace_back(settingsSection, n);
    }
    all.emplace_back(programSection, bankFileName);
    all.emplace_back(programSection, programNumberName);
    all.emplace_back(programSection, factoryBankName);
    return all;
}

std::string seedText(std::uint64_t seed)
{
    std::array<char, 24> buffer{};
    const auto r = std::to_chars(buffer.data(), buffer.data() + buffer.size(), seed, 16);
    return {buffer.data(), r.ptr};
}

std::optional<std::uint64_t> seedOf(std::string_view text)
{
    const std::string s{text};
    std::uint64_t v = 0;
    const auto* end = s.c_str() + s.size();
    const auto r = std::from_chars(s.c_str(), end, v, 16);
    if (s.empty() || r.ec != std::errc{} || r.ptr != end)
    {
        return std::nullopt;
    }
    return v;
}

} // namespace session

} // namespace brutalis
