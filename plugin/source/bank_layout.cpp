// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "bank_layout.hpp"

#include "preset_layout.hpp"

#include <brutalis_factory_data.h>

#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace brutalis::banks
{

namespace
{

juce::String folderText(std::string_view s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

} // namespace

const anoesis::interop::BankLayout& layout()
{
    static const anoesis::interop::BankLayout l{
        .root = std::string{root},
        .format = format,
        .subBanks = subBanks,
        .perSubBank = perSubBank,
    };
    return l;
}

std::shared_ptr<const anoesis::interop::Bank> initBank()
{
    static const auto bank = std::make_shared<const anoesis::interop::Bank>(
        anoesis::interop::initBank(layout(), presets::layout(), std::string{initName}));
    return bank;
}

std::shared_ptr<const anoesis::interop::Bank> factoryBank(int version)
{
    // Every released version's file, decoded on first use; each stays in
    // the binary for the sessions that name it.
    static const auto decoded = []
    {
        const std::span<const char> file{brutalis_factory::factory_1_brutalisbank,
                                         static_cast<std::size_t>(brutalis_factory::factory_1_brutalisbankSize)};
        auto loaded = anoesis::interop::decodeBank(layout(), presets::layout(), file, presets::migrations());
        return loaded.bank.has_value() && loaded.refusedSlots.empty()
                   ? std::make_shared<const anoesis::interop::Bank>(
                         std::move(loaded.bank).value_or(anoesis::interop::Bank{}))
                   : nullptr;
    }();
    return version == factoryVersion ? decoded : nullptr;
}

juce::File contentFolder(const SettingsStore& store)
{
    const auto chosen = store.contentFolder();
    if (!chosen.empty() && juce::File::isAbsolutePath(folderText(chosen)))
    {
        return juce::File{folderText(chosen)};
    }
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile(folderText(companyFolder))
        .getChildFile(folderText(productFolder));
}

juce::File banksFolder(const SettingsStore& store)
{
    return contentFolder(store).getChildFile(folderText(banksFolderName));
}

juce::File presetsFolder(const SettingsStore& store)
{
    return contentFolder(store).getChildFile(folderText(presetsFolderName));
}

SharedCache::SharedCache() : anoesis::interop::BankCache(layout(), presets::layout(), presets::migrations()) {}

} // namespace brutalis::banks
