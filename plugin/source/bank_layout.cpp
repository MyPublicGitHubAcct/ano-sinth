// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anoesis Audio

#include "bank_layout.hpp"

#include "preset_layout.hpp"

#include <string>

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
